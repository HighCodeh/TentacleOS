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

import {BleDetectorSession} from './ble_detector.mjs';
export async function showBleDetector(link,kind=0){
 const createSession=()=>new BleDetectorSession(link,kind);
 const dialog=document.createElement('dialog');dialog.className='editor-dialog ble-monitor-dialog ble-responsive-results';
 dialog.innerHTML='<div class="panel-head"><div><h2 data-title>BLE advertisement monitor</h2><p class="muted">Live advertisements from the C5</p></div></div><p class="notice" data-notice>Shows the latest 128 received advertisements, up to 31 payload bytes each. This is not a capture of connected Bluetooth traffic. Radio and transport queues may drop packets.</p><div class="toolbar"><button data-start class="primary">Start scan</button><button data-stop disabled>Stop</button></div><p data-status role="status">Ready. No detector is running.</p><p data-count class="muted">0 matching records</p><div class="scan-table"><table><thead><tr><th>Address</th><th>Name / indication</th><th>RSSI</th><th>Last seen</th></tr></thead><tbody data-rows></tbody></table></div><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s);let session=createSession(),busy=false,closing=false,disposed=false,closeRequested=false,timer=null,finish;
 $('[data-title]').textContent=kind===0?'Tracker indicators':'Suspicious BLE modules';
 $('[data-notice]').textContent=kind===0?'Manufacturer-based matches from the native tracker detector. Apple, Samsung or Tile advertisements do not prove that a device is a tracker. Up to 50 current-session records.':'Name-based matches from the native skimmer detector. A matching module name does not prove the presence of a skimmer. Up to 50 current-session records.';
 const done=new Promise(resolve=>finish=resolve);
 const clear=()=>{clearTimeout(timer);timer=null;};
 const controls=()=>{$('[data-start]').disabled=busy||closing||session.used||!link.connected;$('[data-stop]').disabled=busy||closing||!session.used||!link.connected;$('[data-close]').disabled=closing;};
 const status=(message,error=false)=>{$('[data-status]').textContent=message;$('[data-status]').classList.toggle('error',error);};
 const render=()=>{$('[data-count]').textContent=`${session.rows.length} matching records · capacity 50`;$('[data-rows]').replaceChildren();for(const sample of session.rows){const row=document.createElement('tr');const indication=kind===0?(['Unknown','Apple manufacturer','Samsung manufacturer','Tile manufacturer','Chipolo'][sample.type]||'Unknown'):sample.reason;for(const [label,value] of [['Address',sample.address],['Name / indication',[sample.name,indication].filter(Boolean).join(' · ')],['RSSI',sample.rssi+' dBm'],['Last seen',(sample.ageMs/1000).toFixed(1)+' s ago']]){const cell=document.createElement('td');cell.setAttribute('data-label',label);cell.textContent=value;row.append(cell);}$('[data-rows]').append(row);}};
 const poll=async()=>{timer=null;if(disposed||closing||busy||!link.connected)return;busy=true;controls();try{await session.read();if(!disposed&&!closing){render();status(session.active?'Scanning for matching advertisements.':'Detector stopped. Results retained.');if(session.active)timer=setTimeout(poll,1000);}}catch(error){if(!disposed&&!closing)status(error.message,true);}finally{busy=false;if(!disposed)controls();}};

 const stop=async(closeAfter)=>{closeRequested ||= closeAfter;if(disposed||closing)return;closing=true;clear();controls();status('Stopping detector…');try{await session.stop();if(disposed)return;render();status(link.connected?'Detector stopped. Results retained.':'Connection lost; device timeout handles cleanup.');if(closeRequested)dialog.close();}catch(error){if(!disposed)status(error.message,true);}finally{closing=false;if(!disposed)controls();}};
 $('[data-start]').onclick=async()=>{if(busy||closing||disposed||session.used||!link.connected)return;session=createSession();busy=true;render();controls();status('Starting detector…');try{await session.start();if(!disposed&&!closing)timer=setTimeout(poll,0);}catch(error){if(!disposed&&!closing)status(error.message,true);}finally{busy=false;if(!disposed)controls();}};
 $('[data-stop]').onclick=()=>stop(false);$('[data-close]').onclick=()=>stop(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void stop(true);});
 const lost=()=>{void stop(true);};link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;clear();link.removeEventListener('disconnected',lost);dialog.remove();void session.tail.then(finish);},{once:true});
 document.body.append(dialog);dialog.showModal();controls();await done;
}
