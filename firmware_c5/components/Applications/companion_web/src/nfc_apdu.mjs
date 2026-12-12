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


const NFC=0x12, START=0x30, STATUS=0x31, STOP=0x32, SUBMIT=0x33, HISTORY=0x34, CLEAR=0x35;
const STATUS_BYTES=68, HISTORY_HEADER=26, TX_MAX=256, RX_MAX=768, HISTORY_MAX=12;
export const apduStates=['Stopped','Starting','Searching for card','Activating card','Ready','Exchanging','Error','Stopping'];
function viewOf(bytes){
 if(!(bytes instanceof Uint8Array))throw Error('Invalid APDU response.');
 return new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
}
export function parseApduStatus(bytes,ticket=null){
 const view=viewOf(bytes);
 if(bytes.length!==STATUS_BYTES||bytes[4]>1||bytes[5]>=apduStates.length||bytes[7]>7||bytes[16]>HISTORY_MAX||bytes[17]>10||bytes[18]>32||bytes[67]!==0||(ticket!==null&&view.getUint32(0,true)!==ticket))throw Error('Invalid or stale APDU status.');
 return {ticket:view.getUint32(0,true),active:!!bytes[4],state:bytes[5],protocol:bytes[6],trace:!!(bytes[7]&1),manualRegulator:!!(bytes[7]&2),currentLimited:!!(bytes[7]&4),error:view.getInt32(8,true),sequence:view.getUint32(12,true),count:bytes[16],fwi:bytes[19],frameSize:view.getUint16(20,true),regulatorMv:view.getUint16(22,true),amplitude:bytes[24],identifier:bytes.slice(25,25+bytes[17]),ats:bytes.slice(35,35+bytes[18])};
}
export function parseApduHistory(bytes,ticket){
 const view=viewOf(bytes);
 if(bytes.length<HISTORY_HEADER)throw Error('Truncated APDU history.');
 const txLength=view.getUint16(16,true),rxLength=view.getUint16(18,true);
 if(view.getUint32(0,true)!==ticket||txLength>TX_MAX||rxLength>RX_MAX||bytes.length!==HISTORY_HEADER+txLength+rxLength||bytes[22]>4||bytes[23]>7||bytes[25]!==0)throw Error('Invalid or stale APDU history.');
 return {sequence:view.getUint32(4,true),error:view.getInt32(8,true),elapsedUs:view.getUint32(12,true),sw:view.getUint16(20,true),risk:bytes[22],leCorrected:!!(bytes[23]&1),truncated:!!(bytes[23]&2),recovered:!!(bytes[23]&4),exchanges:bytes[24],tx:bytes.slice(HISTORY_HEADER,HISTORY_HEADER+txLength),rx:bytes.slice(HISTORY_HEADER+txLength)};
}
export function apduHex(text){
 if(typeof text!=='string'||text.length>TX_MAX*3)throw Error('APDU exceeds 256 bytes.');
 const compact=text.replace(/\s/g,'');
 if(!/^(?:[a-fA-F0-9]{2}){4,256}$/.test(compact))throw Error('Enter 4–256 complete hexadecimal bytes.');
 return Uint8Array.from(compact.match(/../g),byte=>parseInt(byte,16));
}
export function apduSelectAid(text){
 if(typeof text!=='string'||text.length>48)throw Error('AID must contain 1–16 hexadecimal bytes.');
 const compact=text.replace(/\s/g,'');
 if(!/^(?:[a-fA-F0-9]{2}){1,16}$/.test(compact))throw Error('AID must contain 1–16 hexadecimal bytes.');
 return '00 A4 04 00 '+(compact.length/2).toString(16).padStart(2,'0').toUpperCase()+' '+compact.match(/../g).join(' ').toUpperCase()+' 00';
}
export class ApduSession{
 constructor(link){this.link=link;this.ticket=0;this.used=false;this.closing=false;this.tail=Promise.resolve();this.retired=false;this.lost=()=>{this.retired=true;};link.addEventListener?.('disconnected',this.lost);}
 dispose(){this.retired=true;this.link.removeEventListener?.('disconnected',this.lost);}
 async command(op,payload){
  if(this.retired||this.link.connected===false)throw Error('APDU connection ended. Reopen after reconnecting.');
  const result=await this.link.command(NFC,op,payload);
  if(this.retired||this.link.connected===false)throw Error('APDU connection ended. Reopen after reconnecting.');
  return result;
 }
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 payload(extra=0){const data=new Uint8Array(4+extra);new DataView(data.buffer).setUint32(0,this.ticket,true);return data;}
 start(){
  if(this.used||this.closing)return Promise.reject(Error('APDU session already started.'));
  this.used=true;
  return this.queue(async()=>{const bytes=await this.command(START,new Uint8Array());if(!(bytes instanceof Uint8Array)||bytes.length!==4)throw Error('Invalid APDU start acknowledgement. Stop to recover.');this.ticket=viewOf(bytes).getUint32(0,true);if(!this.ticket)throw Error('Missing APDU session identifier. Stop to recover.');});
 }
 request(command,extra=null){
  if(!this.ticket||this.closing)return Promise.reject(Error('APDU session is unavailable.'));
  return this.queue(async()=>{const payload=this.payload(extra?.length??0);if(extra)payload.set(extra,4);try{return await this.command(command,payload);}finally{payload.fill(0);}});
 }
 async status(){return parseApduStatus(await this.request(STATUS),this.ticket);}
 async history(index){if(!Number.isInteger(index)||index<0||index>=HISTORY_MAX)throw Error('Invalid APDU history index.');return parseApduHistory(await this.request(HISTORY,Uint8Array.of(index)),this.ticket);}
 async submit(text,confirmed=false){
  if(typeof confirmed!=='boolean')throw Error('Invalid APDU confirmation.');
  const bytes=apduHex(text),extra=new Uint8Array(bytes.length+1);extra[0]=Number(confirmed);extra.set(bytes,1);bytes.fill(0);
  try{const result=await this.request(SUBMIT,extra);if(result.length)throw Error('Invalid APDU submission acknowledgement.');}finally{extra.fill(0);}
 }
 async clear(){const result=await this.request(CLEAR);if(result.length)throw Error('Invalid APDU clear acknowledgement.');}
 async stop(){
  this.closing=true;await this.tail;
  if(!this.used||this.retired||!this.link.connected)return null;
  return this.queue(async()=>{if(!this.link.connected)return null;const result=parseApduStatus(await this.command(STOP,this.ticket?this.payload():new Uint8Array()),this.ticket||null);if(!result.active)this.used=false;return result;});
 }
}
