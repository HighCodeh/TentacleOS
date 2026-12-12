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

import { checkedUpdate } from './checked_update.mjs';

export function saveSettings(link,section,data,options={}) {
 const payload=new Uint8Array(data.length+1);payload[0]=section;payload.set(data,1);
 return checkedUpdate(link,payload,{...options,startOp:0x4d,statusOp:0x66,label:'Settings'});
}

const SECTION_NAMES=['Interface','Sound & haptics','Section 2','LED brightness','Battery saver','LED colors','Charge limit','UI sounds','Section 8','Haptic intensity'];
const RETRY_DELAY_MS = 100;
const SECTION_LIMIT = 8;
const HAPTIC_INTENSITY_SECTION = 9;
export class SettingsQueue {
 constructor({send,isBusy,onResult,schedule=(fn,ms)=>setTimeout(fn,ms),cancel=id=>clearTimeout(id)}){
  this.send=send;this.isBusy=isBusy;this.onResult=onResult;this.schedule=schedule;this.cancel=cancel;
  this.failures=new Map();this.pending=new Map();this.timer=null;this.sending=false;this.epoch=0;
 }
 put(section,data){
  if(!Number.isInteger(section)||section<0||(section>=SECTION_LIMIT&&section!==HAPTIC_INTENSITY_SECTION))throw new Error('Invalid settings section.');
  this.pending.set(section,data.slice());this.arm(0);
 }
 arm(delay){if(this.timer===null&&!this.sending&&this.pending.size)this.timer=this.schedule(()=>{this.timer=null;void this.flush();},delay);}
 clear(){this.epoch++;this.failures.clear();this.pending.clear();if(this.timer!==null)this.cancel(this.timer);this.timer=null;}
 feedback(completedSection=null,error=null){
  const pending=this.pending.size+(this.sending&&completedSection===null?1:0);
  const parts=[];
  if(completedSection!==null)parts.push(SECTION_NAMES[completedSection]+(error?' was not confirmed.':' applied and saved.'));
  if(pending)parts.push(`${pending} section${pending===1?'':'s'} still pending.`);
  if(this.failures.size)parts.push('Not confirmed: '+[...this.failures].map(([section,failure])=>SECTION_NAMES[section]+' ('+failure.message+')').join('; ')+'. Reload settings or explicitly retry these changes.');
  return parts.join(' ')||'No pending settings changes.';
 }
 async flush(){
  if(this.sending||!this.pending.size)return;
  if(this.isBusy()){this.arm(RETRY_DELAY_MS);return;}
  const [section,data]=this.pending.entries().next().value,epoch=this.epoch;
  this.pending.delete(section);this.sending=true;
  try{await this.send(section,data);if(epoch===this.epoch){this.failures.delete(section);this.onResult(section,null);}}
  catch(error){if(epoch===this.epoch){this.failures.set(section,error);this.onResult(section,error);}}
  finally{this.sending=false;this.arm(0);}
 }
}
