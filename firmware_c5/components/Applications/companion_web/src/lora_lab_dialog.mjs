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


import {LoRaLabSession,labFrequencies} from './lora_lab.mjs';
export async function showLoRaLab(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML=`<div class="panel-head"><div><h2>LoRa Radio Lab</h2><p class="muted">Receive only · SX1262 · SF7 / 125 kHz / CR 4/5</p></div></div><p class="notice">Leave the mesh before starting. This diagnostic uses the private sync word and never transmits; it is not a RNode/KISS modem.</p><fieldset class="form" data-config><label>Frequency<select data-frequency>${labFrequencies.map(hz=>`<option value="${hz}" ${hz===906875000?'selected':''}>${(hz/1e6).toFixed(3)} MHz</option>`).join('')}</select></label><button data-start class="primary">Start receiving</button></fieldset><h3 data-rssi>RSSI —</h3><svg viewBox="0 0 300 80" role="img" aria-label="Recent RSSI samples" class="lora-rssi-trace"><polyline data-trace fill="none" stroke="currentColor" stroke-width="2"/></svg><p data-range class="muted">Minimum / average / maximum —</p><dl class="details"><div><dt>Packets</dt><dd data-packets>—</dd></div><div><dt>CRC / header errors</dt><dd data-errors>—</dd></div><div><dt>Chip / device errors</dt><dd data-chip>—</dd></div><div><dt>BUSY / DIO1</dt><dd data-pins>—</dd></div></dl><h3>Last packet</h3><pre data-packet class="notice protocol-description">No packet received.</pre><p data-status role="status">Radio idle.</p><div class="dialog-actions toolbar"><button data-reset disabled>Reset counters</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector),status=$('[data-status]');let session=new LoRaLabSession(link),busy=false,closing=false,disposed=false,timer=null,finish,history=[],pollGeneration=0;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{$('[data-config]').disabled=busy||closing||session.opened;$('[data-reset]').disabled=busy||closing||!session.opened;$('[data-stop]').disabled=busy||closing||!session.opened;$('[data-close]').disabled=closing;};
 const cancelPoll=()=>{pollGeneration++;if(timer!==null)clearTimeout(timer);timer=null;};
 const paint=value=>{
  status.textContent=value.stopping?'Stopping…':value.state+(value.error?' · 0x'+(value.error>>>0).toString(16):'');
  status.classList.toggle('error',!!value.error);
  $('[data-rssi]').textContent=value.rssi===null?'RSSI —':`RSSI ${value.rssi} dBm`;
  $('[data-range]').textContent=value.samples?`Min ${value.min} · Average ${value.average} · Max ${value.max} dBm · ${value.samples} samples`:'Waiting for RSSI samples';
  if(value.rssi!==null){history.push(value.rssi);if(history.length>60)history.shift();$('[data-trace]').setAttribute('points',history.map((rssi,index)=>`${index*300/59},${80-Math.max(0,Math.min(100,rssi+130))*0.8}`).join(' '));}
  $('[data-packets]').textContent=value.packets;$('[data-errors]').textContent=`${value.crc} / ${value.headers}`;
  $('[data-chip]').textContent=`0x${value.chip.toString(16)} / 0x${value.deviceErrors.toString(16)}`;$('[data-pins]').textContent=`${Number(value.busy)} / ${Number(value.dio)}`;
  $('[data-packet]').textContent=value.length?`${value.length} bytes · ${value.packetRssi} dBm · SNR ${value.snr} dB
${Array.from(value.prefix,byte=>byte.toString(16).padStart(2,'0')).join(' ')}${value.length>12?' …':''}`:'No packet received.';
 };
 const poll=async()=>{timer=null;if(disposed||closing||busy||!session.opened)return;const generation=pollGeneration;try{const value=await session.status();if(disposed||closing||generation!==pollGeneration)return;paint(value);if(value.state==='Receiving'||value.state==='Starting')timer=setTimeout(poll,500);}catch(error){if(!disposed&&!closing&&generation===pollGeneration){status.textContent=error.message;status.classList.add('error');}}};
 const execute=async work=>{if(busy||closing||disposed)return;busy=true;cancelPoll();controls();try{await work();if(!disposed&&!closing)status.classList.remove('error');}catch(error){if(!disposed&&!closing){status.textContent=error.message;status.classList.add('error');}}finally{busy=false;if(!disposed){controls();if(session.opened&&!closing)timer=setTimeout(poll,500);}}};
 const release=async exit=>{if(closing||disposed)return;closing=true;cancelPoll();controls();status.textContent='Stopping Radio Lab…';try{if(link.connected)await session.close();if(disposed)return;if(exit){dialog.close();return;}session=new LoRaLabSession(link);status.textContent='Radio stopped.';status.classList.remove('error');}catch(error){if(!disposed){status.textContent=error.message;status.classList.add('error');}}finally{closing=false;if(!disposed)controls();}};
 $('[data-start]').onclick=()=>void execute(async()=>{history=[];$('[data-trace]').setAttribute('points','');await session.start(Number($('[data-frequency]').value));if(!disposed&&!closing)status.textContent='Starting receiver…';});
 $('[data-reset]').onclick=()=>void execute(async()=>{await session.reset();history=[];$('[data-trace]').setAttribute('points','');});
 $('[data-stop]').onclick=()=>void release(false);$('[data-close]').onclick=()=>void release(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void release(true);});const lost=()=>dialog.close();link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;cancelPoll();link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});document.body.append(dialog);dialog.showModal();controls();await done;
}
