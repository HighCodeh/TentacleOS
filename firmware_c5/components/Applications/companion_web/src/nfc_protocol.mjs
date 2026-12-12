// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.


const NFC=0x12,START=0x20,STATUS=0x21,STOP=0x22,STATUS_BYTES=492;
export const nfcReadTypes=['Ultralight / NTAG','NDEF','ISO15693 / NFC-V','FeliCa','DESFire','ST25TB','SLIX','NTAG4xx','Texkom','MIFARE Plus','MIFARE Classic · full capture'];
export const nfcReadEmulation=new Map([[0,15],[3,17],[4,16],[6,21],[7,18],[8,22]]);
export const nfcFileTypes=['Ultralight / NTAG','DESFire','FeliCa','NTAG4xx','Type 4 NDEF','NFC-V / SLIX','MIFARE Classic','MIFARE Plus'];
export function parseNfcProtocol(bytes,ticket=null,operation=null){
 if(!(bytes instanceof Uint8Array)||bytes.length!==STATUS_BYTES)throw Error('Invalid NFC read response.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),id=view.getUint32(0,true);
 if(bytes[4]>1||bytes[5]>4||(bytes[6]>43&&bytes[6]!==46)||bytes[7]>7||
    (ticket!==null&&id!==ticket)||(operation!==null&&bytes[6]!==operation)||
    (!!bytes[4]!== (bytes[5]===1)))throw Error('NFC read state changed or is malformed.');
 const text=(offset,length)=>{
  const field=bytes.subarray(offset,offset+length),end=field.indexOf(0);
  if(end<0)throw Error('Unterminated NFC result.');
  return new TextDecoder().decode(field.subarray(0,end));
 };
 return {ticket:id,running:!!bytes[4],state:bytes[5],operation:bytes[6],error:view.getInt32(8,true),
  heading:text(12,32),lines:Array.from({length:bytes[7]},(_,i)=>text(44+i*64,64))};
}
export function parseNfcPage(bytes,ticket,page){
 if(!(bytes instanceof Uint8Array)||bytes.length<9||bytes.length>776)throw Error('Invalid NFC page size.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),count=view.getUint16(6,true);
 if(view.getUint32(0,true)!==ticket||view.getUint16(4,true)!==page||!count||page>=count||bytes.at(-1)!==0||bytes.subarray(8,-1).includes(0))throw Error('NFC page changed or is malformed.');
 return {page,count,text:new TextDecoder('utf-8',{fatal:true}).decode(bytes.subarray(8,-1))};
}
export class NfcProtocolSession{
 constructor(link){this.link=link;this.tail=Promise.resolve();this.ticket=0;this.operation=null;this.state=0;this.used=false;this.completed=false;this.closing=false;}
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 start(operation,credentials=null){
  if(this.used||this.closing||!Number.isInteger(operation)||operation<0||operation>=nfcReadTypes.length)return Promise.reject(Error('Invalid NFC reader selection or state.'));
  const selector=operation===10?42:operation;
  let payload=Uint8Array.of(selector);
  if(credentials!==null&&operation===6){
   if(!Array.isArray(credentials.slix)||credentials.slix.length!==5||credentials.slix.some(value=>typeof value!=='string'||(value!==''&&!/^[0-9a-fA-F]{8}$/.test(value))))return Promise.reject(Error('Use eight hexadecimal characters for each SLIX password, or leave it blank.'));
   payload=new Uint8Array(22);payload[0]=6;
   credentials.slix.forEach((value,index)=>{if(value){payload[1]|=1<<index;for(let i=0;i<4;i++)payload[2+index*4+i]=parseInt(value.slice(i*2,i*2+2),16);}});
  }else if(credentials!==null){
   if(![0,3,9].includes(operation)||typeof credentials.key!=='string'||!/^[0-9a-fA-F]{32}$/.test(credentials.key)||
      typeof credentials.secure!=='boolean'||(credentials.secure&&operation!==0))return Promise.reject(Error('Enter a 16-byte hexadecimal key for a supported reader.'));
   payload=new Uint8Array(18);payload[0]=operation;payload[1]=credentials.secure?3:1;
   for(let i=0;i<16;i++)payload[i+2]=parseInt(credentials.key.slice(i*2,i*2+2),16);
  }
  this.used=true;this.completed=false;this.operation=selector;
  return this.queue(async()=>{
   let data;
   try{data=await this.link.command(NFC,START,payload);}
   finally{payload.fill(0);}
   if(data.length!==4)throw Error('Invalid NFC start acknowledgement. Stop to recover.');
   this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid NFC operation identifier. Stop to recover.');
  });
 }
 createType4(confirmed=false){
  if(confirmed!==true||this.used||this.closing)return Promise.reject(Error('Confirm Type 4 application creation before starting.'));
  this.used=true;this.completed=false;this.operation=46;this.ticket=0;
  return this.queue(async()=>{
   const data=await this.link.command(NFC,START,Uint8Array.of(46,1));
   if(!(data instanceof Uint8Array)||data.length!==4)throw Error('Invalid Type 4 creation acknowledgement. Stop to recover.');
   this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid Type 4 creation session. Stop to recover.');
  });
 }
 load(kind,filename,expected=null){
  if(this.used||this.closing||!Number.isInteger(kind)||kind<0||kind>=nfcFileTypes.length||typeof filename!=='string'||!filename||/[\\/\r\n\0]/.test(filename)||filename.includes('..'))return Promise.reject(Error('Choose a valid saved NFC profile.'));
  const name=new TextEncoder().encode(filename);if(name.length>109)return Promise.reject(Error('NFC filename is too long.'));
  const selector=kind===7?27:kind===6?25:kind===5?23:10+kind;
  if(expected!==null&&(!(expected instanceof Uint8Array)||expected.length!==50||expected[34]<1||expected[34]>10||!((kind===0&&expected[33]===7)||(kind===5&&[5,11].includes(expected[33]))||(kind===6&&expected[33]===6)||(kind===7&&expected[33]===8))))return Promise.reject(Error('Profile does not match the selected card technology.'));
  const payload=new Uint8Array(name.length+(expected?14:1));
  if(expected){payload[0]=45;payload[1]=selector;payload[2]=expected[33];payload[3]=expected[34];payload.set(expected.subarray(35,45),4);payload.set(name,14);}
  else{payload[0]=selector;payload.set(name,1);}
  this.used=true;this.completed=false;this.operation=selector;
  return this.queue(async()=>{const data=await this.link.command(NFC,START,payload);if(data.length!==4)throw Error('Invalid NFC load acknowledgement. Stop to recover.');this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);if(!this.ticket)throw Error('Invalid NFC operation identifier. Stop to recover.');});
 }
 loadTexkom(record){return this.loadSavedCard(record,true);}
 loadSavedCard(record,texkomOnly=false){
  if(this.used||this.closing||!(record instanceof Uint8Array)||record.length!==50||record[0]>=16||(![5,11,12].includes(record[33])||(texkomOnly&&record[33]!==12))||record[34]<1||record[34]>10||!record.subarray(1,33).includes(0))return Promise.reject(Error('Choose a valid saved NFC-V, SLIX or Texkom card.'));
  const isV=record[33]!==12,bytes=new DataView(record.buffer,record.byteOffset,record.byteLength).getUint16(48,true);
  if(isV&&(record[34]!==8||bytes<7||bytes>2048))return Promise.reject(Error('Saved NFC-V data is incomplete.'));
  const payload=new Uint8Array(51);payload[0]=isV?39:24;payload.set(record,1);
  this.used=true;this.completed=false;this.operation=payload[0];
  return this.queue(async()=>{
   const data=await this.link.command(NFC,START,payload);
   if(data.length!==4)throw Error('Invalid NFC load acknowledgement. Stop to recover.');
   this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid NFC operation identifier. Stop to recover.');
  });
 }
 emulate(allowWrites=false){
  if(!allowWrites)return this.profileAction(false);
  if(this.used||this.closing||!this.completed||!this.ticket||![23,27].includes(this.operation))return Promise.reject(Error('Load a Plus or NFC-V file profile before enabling session changes.'));
  return this.ticketAction(this.operation===23?40:29);
 }
 writeSt25tb(block,data){
  if(this.used||this.closing||!this.completed||!this.ticket||this.operation!==5||!Number.isInteger(block)||block<0||block>255||!(data instanceof Uint8Array)||data.length!==4)return Promise.reject(Error('Read ST25TB first, then choose a block and four data bytes.'));
  const payload=new Uint8Array(10);payload[0]=33;payload.set(this.payload(),1);payload[5]=block;payload.set(data,6);
  this.operation=33;this.ticket=0;this.used=true;this.completed=false;this.state=1;
  return this.queue(async()=>{
   const reply=await this.link.command(NFC,START,payload);
   if(reply.length!==4)throw Error('Invalid ST25TB write acknowledgement. Stop to recover.');
   this.ticket=new DataView(reply.buffer,reply.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid ST25TB write session. Stop to recover.');
  });
 }
 writeClassic(value,isText=false){
  if(this.used||this.closing||typeof isText!=='boolean'||typeof value!=='string'||!value||value.includes('\0'))return Promise.reject(Error('Choose a Classic dump or enter NDEF text.'));
  if(!isText&&(/[\\/\r\n]/.test(value)||value.includes('..')||!value.endsWith('.bin')))return Promise.reject(Error('Choose a raw Classic .bin dump.'));
  const encoded=new TextEncoder().encode(value);
  if(encoded.length>(isText?512:109))return Promise.reject(Error('Classic write input is too long.'));
  const payload=new Uint8Array(encoded.length+1);payload[0]=isText?38:37;payload.set(encoded,1);encoded.fill(0);
  this.used=true;this.completed=false;this.operation=payload[0];this.ticket=0;
  return this.queue(async()=>{
   let data;
   try{data=await this.link.command(NFC,START,payload);}finally{payload.fill(0);}
   if(!(data instanceof Uint8Array)||data.length!==4)throw Error('Invalid Classic write acknowledgement. Stop to recover.');
   this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid Classic write session. Stop to recover.');
  });
 }
 writeUlAes(copyKey=false){
  if(typeof copyKey!=='boolean'||this.used||this.closing||!this.completed||!this.ticket||this.operation!==10)return Promise.reject(Error('Load an Ultralight AES profile before writing a card.'));
  return this.ticketAction(copyKey?36:35);
 }
 writeSlix(){
  if(this.used||this.closing||!this.completed||!this.ticket||this.operation!==23)return Promise.reject(Error('Load a SLIX profile before restoring a card.'));
  return this.ticketAction(34);
 }
 writePlus(encrypted=true){
  if(typeof encrypted!=='boolean'||this.used||this.closing||!this.completed||!this.ticket||this.operation!==27)return Promise.reject(Error('Load a Plus profile before writing a card.'));
  return this.ticketAction(encrypted?31:32);
 }
 releaseClassic(){
  if(![42,43].includes(this.operation)||!this.ticket)return Promise.resolve();
  if(this.used)return Promise.reject(Error('Stop the Classic capture before closing.'));
  const ticket=this.ticket,payload=new Uint8Array(5);payload[0]=44;payload.set(this.payload(),1);
  return this.queue(async()=>{
   if(!this.link.connected)throw Error('Disconnected before Classic cleanup.');
   const reply=await this.link.command(NFC,START,payload);
   if(reply.length!==4||new DataView(reply.buffer,reply.byteOffset,4).getUint32(0,true)!==ticket)throw Error('Classic cleanup was not confirmed. Retry Close.');
   this.ticket=0;this.operation=null;this.completed=false;this.state=0;
  });
 }
 saveClassic(){
  if(this.used||this.closing||!this.ticket||!((this.operation===42&&[2,3,4].includes(this.state))||(this.operation===43&&[3,4].includes(this.state))))return Promise.reject(Error('Finish or stop a Classic capture before saving its retained data.'));
  return this.ticketAction(43);
 }
 saveSession(){
  const isV=[40,41].includes(this.operation);
  const mutable=isV?40:29,save=isV?41:30;
  if(this.used||!this.ticket||!((this.operation===mutable&&this.state===4)||(this.operation===save&&[3,4].includes(this.state))))return Promise.reject(Error('Stop a mutable session before saving its copy.'));
  return this.ticketAction(save);
 }
 savePlus(){
  if(this.used||!this.ticket||!((this.operation===29&&this.state===4)||(this.operation===30&&[3,4].includes(this.state))))return Promise.reject(Error('Stop a mutable Plus session before saving its copy.'));
  return this.ticketAction(30);
 }
 ticketAction(operation){
  const payload=new Uint8Array(5);payload[0]=operation;payload.set(this.payload(),1);
  this.closing=false;this.operation=operation;this.ticket=0;this.used=true;this.completed=false;this.state=1;
  return this.queue(async()=>{
   const data=await this.link.command(NFC,START,payload);
   if(data.length!==4)throw Error('Invalid NFC action acknowledgement. Stop to recover.');
   this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid NFC action session. Stop to recover.');
  });
 }
 writeType4(){return this.profileAction(true);}
 profileAction(write){
  const read=!write&&nfcReadEmulation.has(this.operation);
  if(this.used||this.closing||!this.completed||!this.ticket||(!read&&this.operation!==39&&this.operation!==27&&this.operation!==25&&this.operation!==24&&this.operation!==23&&(this.operation<10||this.operation>14))||(write&&this.operation!==14))return Promise.reject(Error('Load the matching profile successfully before starting this action.'));
  const payload=this.payload();this.operation=write?20:read?nfcReadEmulation.get(this.operation):this.operation===27?28:this.operation===25?26:this.operation===24?22:(this.operation===23||this.operation===39)?21:this.operation+5;this.ticket=0;this.used=true;this.completed=false;
  return this.queue(async()=>{const data=await this.link.command(NFC,write?0x25:0x24,payload);if(data.length!==4)throw Error('Invalid NFC profile action acknowledgement. Stop to recover.');this.ticket=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);if(!this.ticket)throw Error('Invalid NFC profile action session. Stop to recover.');});
 }
 payload(){const data=new Uint8Array(4);new DataView(data.buffer).setUint32(0,this.ticket,true);return data;}
 status(){
  if(!this.ticket||this.closing)return Promise.reject(Error('NFC reader has no active status request.'));
  return this.queue(async()=>{
   const result=parseNfcProtocol(await this.link.command(NFC,STATUS,this.payload()),this.ticket,this.operation);
   if(!result.running)this.used=false;
   this.completed=result.state===2;this.state=result.state;
   return result;
  });
 }
 page(page){
  if(!this.ticket||this.used||this.closing||!Number.isInteger(page)||page<0||page>65535)return Promise.reject(Error('NFC details are unavailable during a read.'));
  return this.queue(async()=>{
   const payload=new Uint8Array(6),view=new DataView(payload.buffer);view.setUint32(0,this.ticket,true);view.setUint16(4,page,true);
   return parseNfcPage(await this.link.command(NFC,0x23,payload),this.ticket,page);
  });
 }
 async stop(){
  this.closing=true;await this.tail;
  if(!this.used||!this.link.connected)return null;
  return this.queue(async()=>{
   if(!this.link.connected)return null;
   const result=parseNfcProtocol(await this.link.command(NFC,STOP,this.ticket?this.payload():new Uint8Array()),
     this.ticket||null,this.ticket?this.operation:null);
   if(!this.ticket){this.ticket=result.ticket;this.operation=result.operation;}
   if(!result.running)this.used=false;
   this.completed=result.state===2;this.state=result.state;
   return result;
  });
 }
}
