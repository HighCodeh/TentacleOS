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


const INFO=0x67,OPEN=0x68,SET=0x69,CLOSE=0x6a;
function pinValid(pin){return Number.isInteger(pin)&&pin>=1&&pin<=18;}
function text(data){const end=data.indexOf(0);if(end<0)throw new Error('Unterminated GPIO text.');return new TextDecoder('utf-8',{fatal:true}).decode(data.subarray(0,end));}
export function parseGpioInfo(data,pin){
 if(data.length!==98||data[0]!==1||data[1]!==pin||!pinValid(pin)||data[3]>7||data[4]>1||data[9]>1||!([0,1,2,3,255].includes(data[5]))||![6,7].every(index=>[0,1,255].includes(data[index]))||(data[8]>100&&data[8]!==255))throw new Error('Invalid GPIO snapshot.');
 return {pin: data[1],gpio:data[2]===255?null:data[2],class:data[3],actionable:!!data[4],mode:data[5]===255?null:data[5],level:data[6]===255?null:!!data[6],input:data[7]===255?null:!!data[7],duty:data[8]===255?null:data[8],owned:!!data[9],label:text(data.subarray(10,26)),function:text(data.subarray(26,50)),owner:text(data.subarray(50,98))};
}
export class GpioSession{
 constructor(link){this.link=link;this.pending=Promise.resolve();this.opened=false;this.closing=false;this.retired=false;}
 retire(){this.retired=true;this.closing=true;}
 queue(work){const result=this.pending.then(()=>{if(this.retired)throw new Error('GPIO session disconnected.');return work();});this.pending=result.catch(()=>{});return result;}
 info(pin){if(!pinValid(pin))return Promise.reject(new Error('Invalid header pin.'));return this.queue(async()=>parseGpioInfo(await this.link.command(0,INFO,Uint8Array.of(pin)),pin));}
 open(){if(this.closing||this.opened)return Promise.reject(new Error('GPIO session already requested.'));this.opened=true;return this.queue(()=>this.link.command(0,OPEN));}
 set(pin,action,value){if(this.closing||!this.opened||!pinValid(pin)||!Number.isInteger(action)||action<0||action>2||!Number.isInteger(value)||value<0||value>[3,1,100][action])return Promise.reject(new Error('Invalid GPIO action.'));return this.queue(()=>this.link.command(0,SET,Uint8Array.of(pin,action,value)));}
 async close({wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
  this.closing=true;await this.pending;if(!this.opened)return;
  for(let attempt=0;attempt<25;attempt++){const data=await this.queue(()=>this.link.command(0,CLOSE));if(data.length!==1||data[0]>1)throw new Error('Invalid GPIO cleanup response.');if(!data[0]){this.opened=false;return;}await wait(200);}
  throw new Error('GPIO cleanup is still pending. Retry Close.');
 }
}
