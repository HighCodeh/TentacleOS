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


export const labFrequencies=[433920000,868100000,906875000,915000000];
export function parseLabStatus(data){
 if(data.length!==53||data[0]!==1||data[1]>3||data[2]>1||data[3]>1||data[33]>1||data[34]>1)throw new Error('Invalid Radio Lab snapshot.');
 const v=new DataView(data.buffer,data.byteOffset,data.byteLength),samples=v.getUint32(12,true);
 return {state:['Idle','Starting','Receiving','Failed'][data[1]],owned:!!data[2],stopping:!!data[3],error:v.getInt32(4,true),frequency:v.getUint32(8,true),samples,packets:v.getUint32(16,true),rssi:samples?v.getInt16(20,true):null,min:samples?v.getInt16(22,true):null,max:samples?v.getInt16(24,true):null,average:samples?v.getInt16(26,true):null,crc:v.getUint16(28,true),headers:v.getUint16(30,true),chip:data[32],busy:!!data[33],dio:!!data[34],length:data[35],packetRssi:v.getInt16(36,true),snr:v.getInt8(38),prefix:data.slice(39,39+Math.min(data[35],12)),deviceErrors:v.getUint16(51,true)};
}
export class LoRaLabSession{
 constructor(link){this.link=link;this.pending=Promise.resolve();this.opened=false;this.closing=false;}
 queue(work){const result=this.pending.then(work);this.pending=result.catch(()=>{});return result;}
 start(frequency){
  if(!labFrequencies.includes(frequency)||this.opened||this.closing)return Promise.reject(new Error('Choose a Radio Lab frequency before starting.'));
  const data=new Uint8Array(4);new DataView(data.buffer).setUint32(0,frequency,true);this.opened=true;
  return this.queue(()=>this.link.command(14,0x19,data));
 }
 status(){if(this.closing)return Promise.reject(new Error('Radio Lab is closing.'));return this.queue(async()=>parseLabStatus(await this.link.command(14,0x1B)));}
 reset(){if(!this.opened||this.closing)return Promise.reject(new Error('Radio Lab is not active.'));return this.queue(()=>this.link.command(14,0x1C));}
 async close({wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
  this.closing=true;await this.pending;if(!this.opened)return;
  for(let attempt=0;attempt<50;attempt++){
   const data=await this.queue(()=>this.link.command(14,0x1A));
   if(data.length!==1||data[0]>1)throw new Error('Invalid Radio Lab stop response.');
   if(!data[0]){this.opened=false;return;}await wait(100);
  }
  throw new Error('Radio cleanup pending. Retry Stop or Close.');
 }
}
