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

import {BleMonitorSession} from './ble_monitor.mjs';
import {BleExposureSession} from './ble_exposure.mjs';
export async function showBleMonitor(link,exposure=false){
 const createSession=()=>exposure?new BleExposureSession(link):new BleMonitorSession(link);
 const dialog=document.createElement('dialog');dialog.className='editor-dialog ble-monitor-dialog ble-responsive-results';
 dialog.innerHTML='<div class="panel-head"><div><h2 data-title>BLE advertisement monitor</h2><p class="muted">Live advertisements from the C5</p></div></div><p class="notice" data-notice>Shows the latest 128 received advertisements, up to 31 payload bytes each. This is not a capture of connected Bluetooth traffic. Radio and transport queues may drop packets.</p><div class="toolbar"><button data-start class="primary">Start listening</button><button data-stop disabled>Stop</button></div><p data-status role="status">Ready. No monitor is running.</p><p data-count class="muted">0 advertisements received</p><div class="scan-table"><table><thead><tr><th>Address</th><th>Type</th><th>RSSI</th><th>Advertisement bytes</th></tr></thead><tbody data-rows></tbody></table></div><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s);let session=createSession(),busy=false,closing=false,disposed=false,closeRequested=false,timer=null,finish;
 if(exposure){$('[data-title]').textContent='Exposure beacons';$('[data-notice]').textContent='Detects service UUID 0xFD6F using the same advertisement fields as the native reader. Up to 100 addresses; entries expire after 60 seconds without a received match. A matching beacon is not evidence of a medical condition or exposure.';}
 const done=new Promise(resolve=>finish=resolve);
 const clear=()=>{clearTimeout(timer);timer=null;};
 const controls=()=>{$('[data-start]').disabled=busy||closing||session.used||!link.connected;$('[data-stop]').disabled=busy||closing||!session.used||!link.connected;$('[data-close]').disabled=closing;};
 const status=(message,error=false)=>{$('[data-status]').textContent=message;$('[data-status]').classList.toggle('error',error);};
 const render=()=>{session.refresh?.();$('[data-count]').textContent=exposure?`${session.matches} matching advertisements · ${session.rows.length} recent addresses · ${session.overflow} capacity drops`: `${session.received} advertisements received · ${session.rows.length} retained · ${session.invalid} invalid frames`;$('[data-rows]').replaceChildren();for(const sample of [...session.rows].reverse()){const row=document.createElement('tr');for(const [label,value] of [['Address',sample.address],['Type',sample.type],['RSSI',sample.rssi+' dBm'],['Advertisement bytes',sample.hex||'Empty payload']]){const cell=document.createElement('td');cell.setAttribute('data-label',label);cell.textContent=value;row.append(cell);}$('[data-rows]').append(row);}};
 const poll=async()=>{timer=null;if(disposed||closing||busy||!link.connected)return;busy=true;controls();try{await session.read();if(!disposed&&!closing){render();status('Listening for advertisements.');timer=setTimeout(poll,1000);}}catch(error){if(!disposed&&!closing)status(error.message,true);}finally{busy=false;if(!disposed)controls();}};
 const stream=event=>{if(event.detail.category===2&&event.detail.op===0x61&&!disposed&&!closing)session.accept(event.detail.payload);};
 const stop=async(closeAfter)=>{closeRequested ||= closeAfter;if(disposed||closing)return;closing=true;clear();controls();status('Stopping monitor…');try{await session.stop();if(disposed)return;render();status(link.connected?'Monitor stopped. Last advertisements retained.':'Connection lost; device timeout handles cleanup.');if(closeRequested)dialog.close();}catch(error){if(!disposed)status(error.message,true);}finally{closing=false;if(!disposed)controls();}};
 $('[data-start]').onclick=async()=>{if(busy||closing||disposed||session.used||!link.connected)return;session=createSession();busy=true;render();controls();status('Starting monitor…');try{await session.start();if(!disposed&&!closing)timer=setTimeout(poll,0);}catch(error){if(!disposed&&!closing)status(error.message,true);}finally{busy=false;if(!disposed)controls();}};
 $('[data-stop]').onclick=()=>stop(false);$('[data-close]').onclick=()=>stop(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void stop(true);});
 const lost=()=>{void stop(true);};link.addEventListener('disconnected',lost);link.addEventListener('stream',stream);
 dialog.addEventListener('close',()=>{disposed=true;clear();link.removeEventListener('disconnected',lost);link.removeEventListener('stream',stream);dialog.remove();void session.tail.then(finish);},{once:true});
 document.body.append(dialog);dialog.showModal();controls();await done;
}
