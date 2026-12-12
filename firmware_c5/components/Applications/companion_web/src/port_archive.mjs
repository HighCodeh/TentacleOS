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


const CATEGORY=1,BROWSE=0x74,PAGE=0x75,CLOSE=0x76;
export const archiveKinds=Object.freeze({networks:0,hosts:1,ports:2,records:3,delete:4});
const HEADER=26,REQUEST=34,ROW_BYTES=[96,24,84,84,0];
function uint(value){return Number.isInteger(value)&&value>=0&&value<=0xffffffff;}
function text(data){const end=data.indexOf(0);if(end<0)throw new Error('Unterminated archive text.');return new TextDecoder('utf-8',{fatal:true}).decode(data.subarray(0,end));}
export function encodeArchiveRequest({kind,previous=false,number=0,cursor=0,path='',host={}}){
 const {ip='',firstRecord=0,count=0}=host;
 if(!Number.isInteger(kind)||kind<0||kind>4||typeof previous!=='boolean'||![number,cursor,firstRecord,count].every(uint))throw new Error('Invalid archive cursor.');
 const name=new TextEncoder().encode(path),address=new TextEncoder().encode(ip);
 if(name.length>95||name.includes(0)||address.length>15||address.includes(0)||(kind===0?name.length!==0:name.length===0))throw new Error('Invalid archive path or host.');
 const data=new Uint8Array(REQUEST+name.length),view=new DataView(data.buffer);
 data.set([kind,Number(previous)]);[number,cursor,firstRecord,count].forEach((value,index)=>view.setUint32(2+index*4,value,true));data.set(address,18);data.set(name,REQUEST);return data;
}
export function parseArchivePage(data,expectedKind){
 if(data.length<HEADER||data[0]!==1||data[1]>4||data[1]!==expectedKind||data[2]>1||data[3]>1||data[4]>1||data[5]>8)throw new Error('Invalid archive page.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),kind=data[1],count=data[5],error=view.getInt32(6,true);
 if(data.length!==HEADER+count*ROW_BYTES[kind]||((data[2]||error||kind===4)&&count))throw new Error('Invalid archive records.');
 const page={kind,busy:!!data[2],partial:!!data[3],hasNext:!!data[4],error,number:view.getUint32(10,true),total:view.getUint32(14,true),cursor:view.getUint32(18,true),nextCursor:view.getUint32(22,true),rows:[]};
 for(let index=0;index<count;index++){
  const start=HEADER+index*ROW_BYTES[kind],row=data.subarray(start,start+ROW_BYTES[kind]);
  if(kind===0)page.rows.push({file:text(row.subarray(0,48)),label:text(row.subarray(48))});
  else if(kind===1)page.rows.push({ip:text(row.subarray(0,16)),firstRecord:view.getUint32(start+16,true),count:view.getUint32(start+20,true)});
  else {const port=view.getUint16(start+16,true),protocol=row[18],state=row[19];if(!port||protocol>1||state>2)throw new Error('Invalid archived port.');page.rows.push({ip:text(row.subarray(0,16)),port,protocol,state,banner:text(row.subarray(20))});}
 }
 return page;
}
export class PortArchiveSession{
 constructor(link){this.link=link;this.pending=Promise.resolve();this.closing=false;this.active=false;this.kind=null;}
 queue(work){const result=this.pending.then(work);this.pending=result.catch(()=>{});return result;}
 browse(request){
  if(this.closing||this.active)return Promise.reject(new Error('Archive request still active.'));
  const data=encodeArchiveRequest(request);this.active=true;this.kind=request.kind;
  return this.queue(()=>this.link.command(CATEGORY,BROWSE,data));
 }
 page(){return this.queue(async()=>{const page=parseArchivePage(await this.link.command(CATEGORY,PAGE),this.kind);if(!page.busy)this.active=false;return page;});}
 async close({wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
  this.closing=true;await this.pending;
  if(this.kind===null)return;
  for(let attempt=0;attempt<25;attempt++){
   const data=await this.queue(()=>this.link.command(CATEGORY,CLOSE));
   if(data.length!==1||data[0]>1)throw new Error('Invalid archive cleanup response.');
   if(!data[0]){this.active=false;this.kind=null;return;}
   await wait(200);
  }
  throw new Error('Archive is still closing. Retry Close.');
 }
}
