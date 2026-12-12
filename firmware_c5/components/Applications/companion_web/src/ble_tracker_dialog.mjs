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

import {TrackerSession,trackerPath} from './ble_tracker.mjs';
import {gattTarget} from './gatt.mjs';
const POLL_MS=300,HISTORY_LIMIT=80;
export async function showTracker(link,scan,{schedule=setTimeout,cancel=clearTimeout}={}){
 const target=gattTarget(scan).slice(0,6),session=new TrackerSession(link,target);
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Track Bluetooth device</h2><p data-target class="muted"></p><div class="card"><strong data-rssi>—</strong><p data-sample>Waiting for an advertisement</p><svg viewBox="0 0 300 100" width="100%" height="160" role="img" aria-label="Recent signal strength, minus 110 to minus 20 dBm"><path data-trace fill="none" stroke="currentColor" stroke-width="2"/></svg></div><p class="notice">Signal strength is not a distance measurement. Walls, antenna orientation and address changes affect it.</p><p data-status role="status"></p><div class="dialog-actions"><button data-stop>Stop tracking</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-target]').textContent=[...target].map(v=>v.toString(16).padStart(2,'0')).join(':').toUpperCase();
 let timer,stopping=false,stopped=false,disposed=false,closeRequested=false,finish;const history=[];
 const done=new Promise(resolve=>finish=resolve);
 const stop=async(close=false)=>{
  closeRequested ||= close;if(stopping)return;stopping=true;cancel(timer);$('[data-stop]').disabled=true;$('[data-close]').disabled=true;
  $('[data-status]').textContent='Stopping tracker…';
  try{await session.close();stopped=true;$('[data-status]').textContent='Tracking stopped. History retained.';if(closeRequested)dialog.close();}
  catch(error){if(!link.connected){await session.close();stopped=true;dialog.close();}else{$('[data-status]').textContent=error.message+' Stop is still pending.';$('[data-stop]').textContent='Retry stop';}}
  finally{stopping=false;if(!disposed){$('[data-stop]').disabled=stopped;$('[data-close]').disabled=false;}}
 };
 const lost=()=>void stop(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void stop(true);});
 dialog.addEventListener('close',()=>{disposed=true;cancel(timer);link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});
 $('[data-stop]').onclick=()=>void stop();$('[data-close]').onclick=()=>void stop(true);
 link.addEventListener('disconnected',lost);document.body.append(dialog);dialog.showModal();
 const poll=async()=>{
  if(stopping||stopped||disposed)return;
  try{const sample=await session.status();if(stopping||stopped||disposed)return;
   $('[data-rssi]').textContent=sample.fresh?`${sample.rssi} dBm`:'—';
   $('[data-sample]').textContent=sample.fresh?`Last seen ${sample.age} ms ago`:sample.valid?`No recent advertisement · last seen ${(sample.age/1000).toFixed(1)} s ago`:'Waiting for an advertisement';
   history.push(sample.fresh?sample.rssi:null);if(history.length>HISTORY_LIMIT)history.shift();$('[data-trace]').setAttribute('d',trackerPath(history));
   $('[data-status]').textContent=sample.active?'Tracking selected address':'Discovery ended. Stop to release the session.';
   if(sample.active)timer=schedule(()=>void poll(),POLL_MS);
  }catch(error){if(!stopping&&!disposed){$('[data-rssi]').textContent='—';$('[data-status]').textContent=error.message+' Stop tracking before trying again.';}}
 };
 try{$('[data-status]').textContent='Starting tracker…';await session.start();if(!stopping&&!stopped&&!disposed)void poll();}
 catch(error){if(!stopping&&!disposed)$('[data-status]').textContent=error.message+' Stop to release any pending session.';}
 await done;
}
