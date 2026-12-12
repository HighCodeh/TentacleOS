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

const CATEGORY=2, START=0x61, MAX_ROWS=128;
export function parseAdvertisement(data){
 if(!(data instanceof Uint8Array)||data.length!==40||data[8]>31||data[6]>3)throw Error('Invalid BLE advertisement.');
 return {address:Array.from(data.slice(0,6)).reverse().map(n=>n.toString(16).padStart(2,'0')).join(':').toUpperCase(),
  type:['Public','Random','Public identity','Random identity'][data[6]],rssi:new DataView(data.buffer,data.byteOffset,40).getInt8(7),
  hex:Array.from(data.slice(9,9+data[8]),n=>n.toString(16).padStart(2,'0')).join(' ').toUpperCase()};
}
export class BleMonitorSession{
 constructor(link){this.retired=false;this.onDisconnect=()=>{this.retired=true;link.removeEventListener?.('disconnected',this.onDisconnect);};this.link=link;this.tail=Promise.resolve();this.used=false;this.closing=false;this.id=0;this.rows=[];this.received=0;this.invalid=0;}
 async command(category,op,payload){if(this.retired||!this.link.connected)throw Error('Monitor connection ended.');const data=await this.link.command(category,op,payload);if(this.retired||!this.link.connected)throw Error('Monitor connection ended.');return data;}
 queue(work){const task=this.tail.then(work);this.tail=task.catch(()=>{});return task;}
 accept(data){if(!this.used||this.closing||this.retired)return;try{const row=parseAdvertisement(data);this.received++;this.rows.push(row);if(this.rows.length>MAX_ROWS)this.rows.shift();}catch{this.invalid++;}}
 start(){
  if(this.used||this.closing||this.retired||!this.link.connected)return Promise.reject(Error('Monitor cannot start in this state.'));
  this.used=true;this.link.addEventListener?.('disconnected',this.onDisconnect);
  return this.queue(async()=>{const data=await this.command(CATEGORY,START);if(data.length!==4)throw Error('Invalid monitor acknowledgement. Stop to recover.');this.id=new DataView(data.buffer,data.byteOffset,4).getUint32(0,true);if(!this.id)throw Error('Invalid monitor session. Stop to recover.');});
 }
 read(){return this.queue(async()=>{if(!this.id||this.closing||!this.link.connected)return;const request=new Uint8Array(8);new DataView(request.buffer).setUint32(0,this.id,true);const alive=await this.command(0xff,0xf0,request);if(alive.length!==1||alive[0]!==1)throw Error('Advertisement monitor session ended.');});}
 stop(){this.closing=true;return this.queue(async()=>{
  if(this.used&&!this.retired&&this.link.connected){
   const request=new Uint8Array(4);new DataView(request.buffer).setUint32(0,this.id,true);
   try{const reply=await this.command(255,0xf2,request);if(reply.length)throw Error('Unexpected stop acknowledgement. Retry Stop.');}
   catch(error){if(!this.retired&&this.link.connected)throw error;}
  }
  this.used=false;this.id=0;this.retired=true;this.link.removeEventListener?.('disconnected',this.onDisconnect);
 });}
}
