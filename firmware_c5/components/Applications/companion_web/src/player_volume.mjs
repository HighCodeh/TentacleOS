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

import {saveSettings} from './settings_queue.mjs';

export function volumePayload(value,sound){
 const volume=Number(value);
 if(!Number.isInteger(volume)||volume<0||volume>100)throw Error('Choose a volume from 0 to 100%.');
 if(!(sound instanceof Uint8Array)||sound.length!==2||sound[0]>100||sound[1]>1)throw Error('Invalid sound settings.');
 return Uint8Array.of(volume,sound[1]);
}

export async function showPlayerVolume(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Speaker volume</h2><p class="muted">Adjust playback without leaving Player</p></div></div><label>Volume <output data-value>—</output><input data-volume type="range" min="0" max="100" disabled></label><p class="hint">Applied to Highboy and saved as the device volume. Vibration is preserved.</p><p data-status role="status">Reading sound settings…</p><div class="dialog-actions"><button data-refresh>Reload</button><button data-save class="primary" disabled>Apply volume</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 let sound=null,pending=false,closing=false,closed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{
  $('[data-volume]').disabled=pending||closing||!sound;
  $('[data-save]').disabled=pending||closing||!sound;
  $('[data-refresh]').disabled=pending||closing;
 };
 const close=()=>{closing=true;controls();if(!pending)dialog.close();else $('[data-status]').textContent='Finishing volume operation…';};
 const disconnected=()=>{closing=true;controls();dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;closing=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 const perform=async work=>{
  if(pending||closing)return;
  pending=true;controls();
  try{await work();}catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;controls();if(closing){if(!closed)dialog.close();else finish();}}
 };
 const readSound=async()=>{const bytes=await link.command(0,0x4b,Uint8Array.of(1));volumePayload(bytes[0],bytes);return bytes;};
 const load=()=>perform(async()=>{sound=null;const bytes=await readSound();if(closing)return;sound=bytes;$('[data-volume]').value=bytes[0];$('[data-value]').textContent=bytes[0]+'%';$('[data-status]').classList.remove('error');$('[data-status]').textContent='Current Highboy volume';});
 $('[data-refresh]').onclick=load;
 $('[data-volume]').oninput=()=>{$('[data-value]').textContent=$('[data-volume]').value+'%';};
 $('[data-save]').onclick=()=>perform(async()=>{
  const target=Number($('[data-volume]').value);
  volumePayload(target,sound);
  $('[data-status]').textContent='Applying and saving volume…';
  const current=await readSound();if(closing)return;
  await saveSettings(link,1,volumePayload(target,current));
  if(!closing){sound=volumePayload(target,current);$('[data-status]').classList.remove('error');$('[data-status]').textContent='Volume applied and saved.';}
 });
 document.body.append(dialog);dialog.showModal();await load();await done;
}
