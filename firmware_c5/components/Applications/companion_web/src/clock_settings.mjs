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

import {showTimePreferences} from './time_preferences.mjs';
import {saveSettings} from './settings_queue.mjs';
const CLOCK_SECTION=8;
const EPOCH_MIN=1735689600;
const EPOCH_MAX=4102444799;
export function encodeClock(value){
 if(!/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}(?::\d{2})?$/.test(value))throw Error('Enter a complete UTC date and time.');
 const normalized=value.length===16?value+':00':value;
 const milliseconds=Date.parse(normalized+'Z'),seconds=milliseconds/1000;
 if(!Number.isInteger(seconds)||seconds<EPOCH_MIN||seconds>EPOCH_MAX||new Date(milliseconds).toISOString().slice(0,19)!==normalized)throw Error('Choose a valid UTC date between 2025 and 2099.');
 const bytes=new Uint8Array(8);new DataView(bytes.buffer).setBigUint64(0,BigInt(seconds),true);return bytes;
}
export function parseClock(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==8)throw Error('Invalid device clock response.');
 const seconds=new DataView(bytes.buffer,bytes.byteOffset,8).getBigUint64(0,true);
 if(seconds<BigInt(EPOCH_MIN)||seconds>BigInt(EPOCH_MAX))throw Error('Device clock is outside the supported date range.');
 return new Date(Number(seconds)*1000).toISOString().slice(0,19);
}
export async function showManualClock(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Date & time</h2><p>Highboy uses UTC for its clock and captures.</p></div></div><div class="form"><label>Date and time (UTC)<input data-clock type="datetime-local" min="2025-01-01T00:00:00" max="2099-12-31T23:59:59" step="1" disabled></label><div class="toolbar"><button data-browser disabled>Use browser clock</button><button data-save class="primary" disabled>Set Highboy clock</button></div></div><p class="notice">The last known time is saved. After power loss, it is only an estimate until synchronized again.</p><p data-status role="status">Reading device clock…</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closed=false,closing=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for clock operation…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;closing=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 const perform=async(work)=>{if(pending||closing)return;pending=true;for(const name of ['clock','save','browser'])$('[data-'+name+']').disabled=true;
  try{await work();}catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;if(closing){if(!closed)dialog.close();else finish();}else{for(const name of ['clock','save','browser'])$('[data-'+name+']').disabled=false;}}
 };
 $('[data-browser]').onclick=()=>{if(!pending&&!closing)$('[data-clock]').value=new Date().toISOString().slice(0,19);};
 $('[data-save]').onclick=()=>perform(async()=>{const bytes=encodeClock($('[data-clock]').value);$('[data-status]').textContent='Applying and saving clock…';await saveSettings(link,CLOCK_SECTION,bytes);if(!closing){$('[data-status]').classList.remove('error');$('[data-status]').textContent='Clock applied and saved.';}});
 document.body.append(dialog);dialog.showModal();
 await perform(async()=>{const bytes=await link.command(0,0x4b,Uint8Array.of(CLOCK_SECTION));if(!closing){$('[data-clock]').value=parseClock(bytes);$('[data-status]').textContent='Device time loaded · UTC';}});
 await done;
}

export async function showClock(link){
 let retired=false;
 const disconnected=()=>{retired=true;};
 link.addEventListener?.('disconnected',disconnected);
 try{
  while(!retired&&link.connected!==false){
   const action=await showTimePreferences(link);
   if(action!=='manual'||retired||link.connected===false)return;
   await showManualClock(link);
  }
 }finally{link.removeEventListener?.('disconnected',disconnected);}
}
