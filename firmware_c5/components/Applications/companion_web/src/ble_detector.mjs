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

const CATEGORY=2, RECORD=0x7c, MAX_RECORDS=50, HEARTBEAT_RECORDS=8;
const START=[0x65,0x64];
const decoder=new TextDecoder();
function text(data,start){const bytes=data.slice(start,start+32),end=bytes.indexOf(0);return decoder.decode(end<0?bytes:bytes.slice(0,end));}
export function parseDetectorRecord(data,kind,id,index){
 if(!(data instanceof Uint8Array)||data.length<10)throw Error('Incomplete detector response.');
 const view=new DataView(data.buffer,data.byteOffset,data.length),valid=data[5];
 if(data[0]!==1||data[1]!==kind||data[2]>1||data[3]>MAX_RECORDS||data[4]!==index||valid>1||view.getUint32(6,true)!==id||data.length!==(valid?97:10)||Boolean(valid)!==(index<data[3]))throw Error('Invalid or stale detector response.');
 const result={active:Boolean(data[2]),count:data[3],record:null};
 if(!valid)return result;
 if(data[16]>3)throw Error('Invalid detector address type.');
 result.record={address:Array.from(data.slice(10,16)).reverse().map(n=>n.toString(16).padStart(2,'0')).join(':').toUpperCase(),addressType:data[16],rssi:view.getInt8(17),ageMs:view.getUint32(18,true),type:data[22],name:text(data,23),reason:text(data,55),sample:Array.from(data.slice(87,97),n=>n.toString(16).padStart(2,'0')).join(' ').toUpperCase()};
 return result;
}
export class BleDetectorSession{
 constructor(link,kind){if(kind!==0&&kind!==1)throw Error('Unknown detector.');this.retired=false;this.onDisconnect=()=>{this.retired=true;link.removeEventListener?.('disconnected',this.onDisconnect);};this.link=link;this.kind=kind;this.id=0;this.used=false;this.closing=false;this.tail=Promise.resolve();this.rows=[];this.active=false;}
 async command(category,op,payload){if(this.retired||!this.link.connected)throw Error('Detector connection ended.');const data=await this.link.command(category,op,payload);if(this.retired||!this.link.connected)throw Error('Detector connection ended.');return data;}
 queue(work){const task=this.tail.then(work);this.tail=task.catch(()=>{});return task;}
 start(){if(this.used||this.closing||this.retired||!this.link.connected)return Promise.reject(Error('Detector cannot start in this state.'));this.used=true;this.link.addEventListener?.('disconnected',this.onDisconnect);return this.queue(async()=>{const data=await this.command(CATEGORY,START[this.kind]);if(data.length!==4)throw Error('Invalid detector acknowledgement. Stop to recover.');this.id=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);if(!this.id)throw Error('Invalid detector session. Stop to recover.');this.active=true;});}
 read(){return this.queue(async()=>{
  if(!this.id||this.closing||!this.link.connected)return;
  const heartbeat=new Uint8Array(8);new DataView(heartbeat.buffer).setUint32(0,this.id,true);
  const alive=await this.command(255,0xf0,heartbeat);if(alive.length!==1||alive[0]!==1)throw Error('Detector session ended.');
  const request=new Uint8Array(6);request[0]=this.kind;new DataView(request.buffer).setUint32(1,this.id,true);
  const rows=new Map();let count=1,active=false;
  for(let index=0;index<count&&index<MAX_RECORDS;index++){
   if(this.closing||!this.link.connected)return;
   if(index>0&&index%HEARTBEAT_RECORDS===0){const ack=await this.command(255,0xf0,heartbeat);if(ack.length!==1||ack[0]!==1)throw Error('Detector session ended.');if(this.closing||!this.link.connected)return;}
   request[5]=index;const result=parseDetectorRecord(await this.command(CATEGORY,RECORD,request),this.kind,this.id,index);
   count=result.count;active=result.active;
   if(result.record)rows.set(result.record.addressType+':'+result.record.address,result.record);
  }
  if(!this.closing){this.rows=[...rows.values()];this.active=active;}
 });}
 stop(){this.closing=true;return this.queue(async()=>{
  if(this.used&&!this.retired&&this.link.connected){
   const request=new Uint8Array(4);new DataView(request.buffer).setUint32(0,this.id,true);
   try{const reply=await this.command(255,0xf2,request);if(reply.length)throw Error('Unexpected stop acknowledgement. Retry Stop.');}
   catch(error){if(!this.retired&&this.link.connected)throw error;}
  }
  this.used=false;this.id=0;this.active=false;this.retired=true;this.link.removeEventListener?.('disconnected',this.onDisconnect);
 });}
}
