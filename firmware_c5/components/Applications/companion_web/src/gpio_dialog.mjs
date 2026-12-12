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


import {GpioSession} from './gpio.mjs';
const POLL_MS=750,MODE_NAMES=['Input','Output','Hi-Z','PWM'];
export async function showGpio(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog gpio-dialog';
 dialog.innerHTML=`<div class="panel-head"><div><h2>External header</h2><p class="muted">Highboy V2.03 · schematic pin numbering</p></div></div><p class="notice">Match the connector pin-1 marking before wiring. Numbers below are schematic positions, not an enclosure view. Use 3.3 V logic; VSYS is not a fixed 5 V output.</p><div class="gpio-layout"><section><h3>J15 · 1–10 / J14 · 11–18</h3><div class="gpio-pins" data-pins></div></section><section class="gpio-detail"><h3 data-title>Select a pin</h3><p data-function></p><p class="muted" data-owner></p><p data-access></p><dl class="details" data-reading></dl><button data-reserve disabled>Reserve GPIO</button><fieldset class="form" data-controls disabled><label>Mode<select data-mode><option value="0">Input</option><option value="1">Output</option><option value="2">Hi-Z</option><option value="3">PWM · 1 kHz</option></select></label><button data-apply>Apply mode</button><div class="toolbar"><button data-low>Set LOW</button><button data-high>Set HIGH</button></div><label>PWM duty (%)<input data-duty type="number" min="0" max="100" step="1" value="0"></label><button data-duty-apply>Apply duty</button></fieldset><button data-release disabled>Release GPIO</button></section></div><p data-status role="status">Reading pin map…</p><div class="dialog-actions"><button data-refresh>Refresh pin</button><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector),pins=new Map();let session=new GpioSession(link),selected=13,reading,busy=false,closing=false,disposed=false,fault=false,inFlight=0,timer,finish;
 const done=new Promise(resolve=>finish=resolve),status=$('[data-status]');
 const settle=()=>{if(disposed&&inFlight===0)finish();};
 const controls=()=>{const writable=reading?.actionable&&reading.owned&&!fault&&!busy&&!closing;
 $('[data-controls]').disabled=!writable;$('[data-reserve]').disabled=busy||closing||fault||!reading?.actionable||session.opened;
 $('[data-release]').disabled=busy||closing||!session.opened;$('[data-refresh]').disabled=busy||closing;
 $('[data-low]').disabled=$('[data-high]').disabled=!writable||reading.mode!==1;$('[data-duty-apply]').disabled=!writable||reading.mode!==3;
 for(const button of pins.values())button.disabled=busy||closing;
 };
 const render=info=>{reading=info;$('[data-title]').textContent='Pin '+info.pin+' · '+info.label;$('[data-function]').textContent=info.function;$('[data-owner]').textContent=info.owner||'No shared peripheral';$('[data-access]').textContent=info.actionable?'GPIO available through an exclusive session.':'Shared peripheral / supply: raw GPIO controls unavailable.';
 const details=$('[data-reading]');details.replaceChildren();for(const [label,value] of [['Mode',info.mode===null?'Not reserved':MODE_NAMES[info.mode]],['Input',info.input===null?'Unavailable':info.input?'HIGH':'LOW'],['Commanded output',info.level===null?'—':info.level?'HIGH':'LOW'],['PWM duty',info.duty===null?'—':info.duty+'%']]){const term=document.createElement('dt'),description=document.createElement('dd');term.textContent=label;description.textContent=value;details.append(term,description);}
 for(const [pin,button] of pins){button.setAttribute('aria-pressed',String(pin===selected));}
 };
 const refresh=async()=>{if(disposed||closing)return;const pin=selected,info=await session.info(pin);if(!disposed&&!closing&&selected===pin)render(info);};
 const schedule=()=>{clearTimeout(timer);if(session.opened&&!fault&&!closing&&!disposed)timer=setTimeout(()=>void execute(refresh,false),POLL_MS);};
 const execute=async(work,isMutation=true)=>{if(busy||closing||disposed)return;busy=true;inFlight++;clearTimeout(timer);controls();try{await work();if(!disposed&&!closing){status.classList.remove('error');status.textContent=session.opened?'GPIO reserved. Close or Release returns the pin to Hi-Z.':'Pin map only: no GPIO session active.';}}catch(error){if(!disposed&&!closing){if(isMutation)fault=true;status.classList.add('error');status.textContent=error.message+' Release GPIO before retrying a failed operation.';}}finally{busy=false;inFlight--;if(!disposed){controls();schedule();}settle();}};
 const release=async exit=>{if(closing||disposed)return;closing=true;inFlight++;clearTimeout(timer);controls();$('[data-close]').disabled=true;status.textContent='Releasing GPIO…';try{if(link.connected)await session.close();if(disposed)return;if(exit){dialog.close();return;}session=new GpioSession(link);fault=false;closing=false;await refresh();status.textContent='GPIO released.';}catch(error){if(!disposed){closing=false;fault=true;status.textContent=error.message;status.classList.add('error');}}finally{inFlight--;if(!disposed){$('[data-close]').disabled=false;controls();}settle();}};
 $('[data-reserve]').onclick=()=>void execute(async()=>{await session.open();await refresh();});
 $('[data-apply]').onclick=()=>void execute(async()=>{await session.set(selected,0,Number($('[data-mode]').value));await refresh();});
 for(const [name,value] of [['low',0],['high',1]])$('[data-'+name+']').onclick=()=>void execute(async()=>{await session.set(selected,1,value);await refresh();});
 $('[data-duty-apply]').onclick=()=>void execute(async()=>{await session.set(selected,2,Number($('[data-duty]').value));await refresh();});
 $('[data-refresh]').onclick=()=>void execute(refresh,false);$('[data-release]').onclick=()=>void release(false);$('[data-close]').onclick=()=>void release(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void release(true);});const lost=()=>{session.retire();dialog.close();};link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;clearTimeout(timer);link.removeEventListener('disconnected',lost);dialog.remove();settle();},{once:true});
 document.body.append(dialog);dialog.showModal();
 void execute(async()=>{for(let pin=1;pin<=18;pin++){const info=await session.info(pin);if(disposed||closing)return;const button=document.createElement('button');button.type='button';button.textContent=pin+' · '+info.label;button.title=info.function+' · '+info.owner;button.setAttribute('aria-pressed',String(pin===selected));button.onclick=()=>{if(busy||closing)return;selected=pin;void execute(refresh,false);};pins.set(pin,button);$('[data-pins]').append(button);if(pin===selected)render(info);}},false);
 await done;
}
