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

const CATEGORY=2,START=0x5c,STOP=0x5d,STATUS=0x7b;
export const TRACKER_FRESH_MS=1500;
export function parseTrackerStatus(data,target){
 if(!(data instanceof Uint8Array)||data.length!==14||data[0]!==1||data[1]>1||data[2]>1||(!data[1]&&data[2]))throw Error('Invalid device tracker status.');
 const address=data.slice(4,10);
 if(target&&address.some((byte,index)=>byte!==target[index]))throw Error('Device tracker target changed. Stop and reopen tracking.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 const active=!!data[1],valid=!!data[2],age=view.getUint32(10,true),rssi=view.getInt8(3);
 return {active,valid,age,rssi,address,fresh:active&&valid&&age<=TRACKER_FRESH_MS};
}
export class TrackerSession{
 constructor(link,target){
  if(!(target instanceof Uint8Array)||target.length!==6)throw Error('Invalid Bluetooth address.');
  this.link=link;this.target=target.slice();this.queue=Promise.resolve();this.closed=false;this.owned=false;this.retired=false;
  this.onDisconnect=()=>{this.retired=true;};
  link.addEventListener?.('disconnected',this.onDisconnect);
 }
 async command(op,payload){
  if(this.retired||this.link.connected===false)throw Error('Tracker connection ended.');
  const response=await this.link.command(CATEGORY,op,payload);
  if(this.retired||this.link.connected===false)throw Error('Tracker connection ended.');
  return response;
 }
 enqueue(work){const task=this.queue.then(work);this.queue=task.catch(()=>{});return task;}
 start(){return this.enqueue(async()=>{if(this.closed)return;if(this.owned)throw Error('Tracker already started.');this.owned=true;await this.command(START,this.target);});}
 status(){return this.enqueue(async()=>{if(this.closed||!this.owned)throw Error('Tracker is closed.');return parseTrackerStatus(await this.command(STATUS),this.target);});}
 close(){this.closed=true;return this.enqueue(async()=>{if(this.owned&&!this.retired&&this.link.connected){try{await this.command(STOP);}catch(error){if(!this.retired&&this.link.connected)throw error;}}this.owned=false;this.retired=true;this.link.removeEventListener?.('disconnected',this.onDisconnect);});}
}

export function trackerPath(history){
 let path='',open=false;
 history.forEach((sample,index)=>{if(sample===null||!Number.isFinite(sample)){open=false;return;}const x=index*300/79,y=100-(Math.max(-110,Math.min(-20,sample))+110)*100/90;path+=`${open?'L':'M'}${x.toFixed(1)},${y.toFixed(1)} `;open=true;});
 return path.trim();
}
