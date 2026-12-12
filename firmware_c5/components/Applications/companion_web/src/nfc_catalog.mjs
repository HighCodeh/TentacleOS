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

const CATEGORY=0x12,START=0x58,STATUS=0x59,STOP=0x5a;
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
export const catalogKinds=new Map([[6,6],[7,0],[8,7],[5,5],[11,5]]);
export function parseCatalog(bytes,ticket){
 if(!(bytes instanceof Uint8Array)||bytes.length<18)throw Error('Invalid catalog response.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 if(bytes[0]!==1||bytes[1]>1||!ticket||view.getUint32(2,true)!==ticket||bytes[14]>4||bytes[15]>1)throw Error('Catalog session changed.');
 const result={running:!!bytes[1],error:view.getInt32(6,true),cursor:view.getUint32(10,true),more:!!bytes[15],rejected:view.getUint16(16,true),files:[]};
 if((result.running||result.error)&&(bytes[14]||result.more||result.rejected||result.cursor))throw Error('Invalid pending catalog response.');
 let offset=18;
 for(let i=0;i<bytes[14];i++){
  const length=bytes[offset++];
  if(!length||length>127||offset+length>bytes.length)throw Error('Invalid catalog filename.');
  const name=new TextDecoder('utf-8',{fatal:true}).decode(bytes.subarray(offset,offset+length));offset+=length;
  if(/[\\/\r\n\0]/.test(name)||name.includes('..'))throw Error('Unsafe catalog filename.');
  result.files.push({name,loadable:length<=109});
 }
 if(offset!==bytes.length)throw Error('Unexpected catalog data.');
 return result;
}
export class NfcCatalogSession{
 constructor(link,record){
  if(!(record instanceof Uint8Array)||record.length!==50||!catalogKinds.has(record[33])||record[34]<1||record[34]>10)throw Error('Choose a supported saved NFC card.');
  this.link=link;this.record=record.slice();this.tail=Promise.resolve();this.ticket=0;this.attempted=false;this.closing=false;
 }
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 payload(){const bytes=new Uint8Array(4);new DataView(bytes.buffer).setUint32(0,this.ticket,true);return bytes;}
 batch(cursor){
  if(this.closing||!Number.isInteger(cursor)||cursor<0||cursor>0xffffffff)return Promise.reject(Error('Invalid catalog cursor.'));
  return this.queue(async()=>{
   const payload=new Uint8Array(16);payload[0]=this.record[33];payload[1]=this.record[34];payload.set(this.record.subarray(35,45),2);new DataView(payload.buffer).setUint32(12,cursor,true);
   this.attempted=true;this.ticket=0;
   const reply=await this.link.command(CATEGORY,START,payload);
   if(reply.length!==4)throw Error('Catalog start was not confirmed. Close to recover.');
   this.ticket=new DataView(reply.buffer,reply.byteOffset,4).getUint32(0,true);
   if(!this.ticket)throw Error('Invalid catalog ticket. Close to recover.');
  });
 }
 status(){if(this.closing||!this.ticket)return Promise.reject(Error('Catalog is unavailable.'));return this.queue(async()=>parseCatalog(await this.link.command(CATEGORY,STATUS,this.payload()),this.ticket));}
 async close({wait=delay}={}){
  this.closing=true;await this.tail;
  if(!this.attempted||!this.link.connected)return;
  if(!this.ticket){await this.link.close();this.attempted=false;return;}
  for(let i=0;i<40;i++){
   const response=await this.queue(()=>this.link.command(CATEGORY,STOP,this.payload()));
   if(response.length!==1||response[0]>1)throw Error('Invalid catalog cleanup response.');
   if(!response[0]){this.attempted=false;return;}
   await wait(150);
  }
  throw Error('Catalog is still stopping. Retry Close.');
 }
}
