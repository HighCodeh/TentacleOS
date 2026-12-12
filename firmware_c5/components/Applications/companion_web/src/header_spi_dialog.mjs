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


import {HeaderSpiSession,parseSpiBytes} from './header_spi.mjs';
export async function showHeaderSpi(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML=`<div class="panel-head"><div><h2>SPI workbench</h2><p class="muted">External header · full-duplex transactions</p></div></div><p class="notice">Schematic pins: SCK 14 · MISO 16 · MOSI 17. Use 3.3 V logic and a common GND. CS stays LOW for each transaction and returns HIGH afterward.</p><fieldset class="form" data-config><label>Clock (Hz)<input data-clock type="number" min="100000" max="4000000" step="100000" value="1000000"></label><label>Mode<select data-mode><option value="0">0 · CPOL 0 / CPHA 0</option><option value="1">1 · CPOL 0 / CPHA 1</option><option value="2">2 · CPOL 1 / CPHA 0</option><option value="3">3 · CPOL 1 / CPHA 1</option></select></label><label>Chip select<select data-cs><option value="9">Pin 9 · control on pin 7</option><option value="7">Pin 7 · control on pin 9</option></select></label><button data-open class="primary">Reserve SPI</button></fieldset><fieldset class="form" data-transfer disabled><label>TX bytes (hex)<textarea data-tx rows="3" maxlength="191" placeholder="00 FF A5"></textarea></label><button data-send class="primary">Transfer once</button><div class="toolbar"><button data-low>Control LOW</button><button data-high>Control HIGH</button></div></fieldset><h3>Received bytes</h3><pre data-rx class="notice">No transaction yet</pre><p data-status role="status">No SPI session active.</p><div class="dialog-actions"><button data-release disabled>Release SPI</button><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector);let session=new HeaderSpiSession(link),busy=false,closing=false,disposed=false,fault=false,finish;
 const done=new Promise(resolve=>finish=resolve),status=$('[data-status]');
 const controls=()=>{$('[data-config]').disabled=busy||closing||session.opened;$('[data-transfer]').disabled=busy||closing||fault||!session.ready;$('[data-release]').disabled=busy||closing||!session.opened;$('[data-close]').disabled=closing;};
 const execute=async work=>{if(busy||closing||disposed)return;busy=true;controls();try{await work();if(!disposed&&!closing){status.classList.remove('error');status.textContent='SPI ready. Transactions run only when requested.';}}catch(error){if(!disposed&&!closing){fault=true;status.classList.add('error');status.textContent=error.message+' Release SPI before retrying.';}}finally{busy=false;if(!disposed)controls();}};
 const release=async exit=>{if(closing||disposed)return;closing=true;controls();status.textContent='Releasing SPI…';try{if(link.connected)await session.close();if(disposed)return;if(exit){dialog.close();return;}session=new HeaderSpiSession(link);fault=false;status.textContent='SPI released.';status.classList.remove('error');}catch(error){if(!disposed){fault=true;status.textContent=error.message;status.classList.add('error');}}finally{closing=false;if(!disposed)controls();}};
 $('[data-open]').onclick=()=>void execute(()=>{const cs=Number($('[data-cs]').value);return session.open({clock:Number($('[data-clock]').value),mode:Number($('[data-mode]').value),cs,control:cs===9?7:9});});
 $('[data-send]').onclick=()=>void execute(async()=>{const data=parseSpiBytes($('[data-tx]').value),rx=await session.transfer(data);if(!disposed&&!closing)$('[data-rx]').textContent=Array.from(rx,value=>value.toString(16).padStart(2,'0').toUpperCase()).join(' ');});
 $('[data-low]').onclick=()=>void execute(()=>session.control(false));$('[data-high]').onclick=()=>void execute(()=>session.control(true));$('[data-release]').onclick=()=>void release(false);$('[data-close]').onclick=()=>void release(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void release(true);});const lost=()=>dialog.close();link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});document.body.append(dialog);dialog.showModal();controls();await done;
}
