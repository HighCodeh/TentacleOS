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


import {ApduSession,apduStates,apduSelectAid} from './nfc_apdu.mjs';
const POLL_MS=700,STOP_WAIT_MS=8000,STOP_RETRY_MS=150;
const hex=bytes=>Array.from(bytes,value=>value.toString(16).padStart(2,'0').toUpperCase()).join(' ');
const PRESETS=[['Custom APDU',''],['Select NDEF application','00 A4 04 00 07 D2 76 00 00 85 01 01 00'],['Select PPSE','00 A4 04 00 0E 32 50 41 59 2E 53 59 53 2E 44 44 46 30 31 00'],['Get challenge','00 84 00 00 08']];
export async function showNfcApdu(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-protocol-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>APDU workbench</h2><p class="muted">ISO-DEP · persistent card session</p></div></div><p class="notice">Keep the card at the Highboy antenna. Commands use the native APDU engine and its confirmation rules. Closing stops the RF session. When enabled by the firmware, the trace is stored at /sdcard/nfc/apdu_trace.log.</p><div class="toolbar"><button data-start class="primary">Connect card</button><button data-stop disabled>Disconnect card</button><button data-reconnect disabled>Reconnect</button></div><p data-state role="status">Ready to connect.</p><pre data-card class="protocol-details"></pre><label>Command preset<select data-preset>'+PRESETS.map(([name],index)=>`<option value="${index}">${name}</option>`).join('')+'</select></label><label>Custom application AID<input data-aid maxlength="48" spellcheck="false" placeholder="D2 76 00 00 85 01 01"></label><button data-select-aid>Prepare SELECT AID</button><label>Command bytes<textarea data-command rows="3" maxlength="768" spellcheck="false" placeholder="00 A4 04 00 …"></textarea></label><label class="check"><input data-confirm type="checkbox">Confirm this command if it authenticates, changes card data or has unknown effects</label><div class="toolbar"><button data-send disabled>Send APDU</button><button data-clear disabled>Clear history</button></div><p data-message role="status"></p><h3>Exchanges</h3><p class="muted">Newest first · up to 12 entries. Clearing this view does not delete the SD trace.</p><div data-history class="capture-list"></div><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 let session=new ApduSession(link),busy=false,closing=false,disposed=false,timer=null,snapshot=null,sequence=null,finish;
 const done=new Promise(resolve=>finish=resolve);
 const clearTimer=()=>{if(timer!==null)clearTimeout(timer);timer=null;};
 const message=(text,error=false)=>{$('[data-message]').textContent=text;$('[data-message]').classList.toggle('error',error);};
 const refresh=()=>{
  const locked=busy||closing||!link.connected;
  $('[data-start]').disabled=locked||session.used;
  $('[data-stop]').disabled=locked||!session.used;
  $('[data-reconnect]').disabled=locked||!session.used;
  $('[data-aid]').disabled=locked;$('[data-select-aid]').disabled=locked;
  $('[data-send]').disabled=locked||snapshot?.state!==4||!snapshot?.active;
  $('[data-clear]').disabled=locked||!session.ticket||session.closing;
  $('[data-preset]').disabled=locked;$('[data-command]').disabled=locked;$('[data-confirm]').disabled=locked;
  $('[data-close]').disabled=closing;
 };
 const paint=value=>{
  snapshot=value;$('[data-state]').textContent=apduStates[value.state]+(value.error?' · error 0x'+(value.error>>>0).toString(16):'');
  $('[data-state]').classList.toggle('error',value.state===6);
  $('[data-card]').textContent=['ID: '+(hex(value.identifier)||'—'),'ATS: '+(hex(value.ats)||'—'),`Frame: ${value.frameSize} bytes · FWI: ${value.fwi}`,`RF: ${value.regulatorMv} mV · amplitude ${value.amplitude}`,`SD trace: ${value.trace?'enabled':'unavailable'}`].join('\n');
 };
 const renderEntries=entries=>{
  const list=$('[data-history]');list.replaceChildren();
  for(const entry of entries){
   const card=document.createElement('article');card.className='node-entry protocol-exchange';
   const title=document.createElement('h4');title.textContent=`#${entry.sequence} · SW ${entry.sw.toString(16).padStart(4,'0').toUpperCase()} · ${(entry.elapsedUs/1000).toFixed(1)} ms`;
   const data=document.createElement('pre');data.className='protocol-details';data.textContent='TX  '+hex(entry.tx)+'\nRX  '+(hex(entry.rx)||'No response');
   const detail=document.createElement('p');detail.className='muted';detail.textContent=[`${entry.exchanges} exchange(s)`,['Read only','Authentication','Mutating','Payment','Unknown'][entry.risk],entry.leCorrected?'Le corrected':'',entry.truncated?'Response truncated':'',entry.recovered?'Session recovered':'',entry.error?'Error 0x'+(entry.error>>>0).toString(16):''].filter(Boolean).join(' · ');
   card.append(title,data,detail);list.append(card);
  }
 };
 const poll=async()=>{
  timer=null;if(disposed||closing||busy||!link.connected)return;
  busy=true;refresh();
  try{
   const value=await session.status();if(disposed||closing)return;paint(value);
   if(sequence!==value.sequence){
    const entries=[];for(let index=0;index<value.count;index++){if(disposed||closing)return;entries.push(await session.history(index));}
    if(disposed||closing)return;renderEntries(entries);sequence=value.sequence;
   }
   if(value.active)timer=setTimeout(poll,POLL_MS);
  }catch(error){if(!disposed&&!closing)message(error.message,true);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-preset]').onchange=()=>{$('[data-command]').value=PRESETS[Number($('[data-preset]').value)]?.[1]??'';$('[data-confirm]').checked=false;};
 $('[data-select-aid]').onclick=()=>{
  if(busy||closing||disposed)return;
  try{$('[data-command]').value=apduSelectAid($('[data-aid]').value);$('[data-preset]').value='0';$('[data-confirm]').checked=false;message('SELECT AID prepared. Review the command, then Send APDU.');}catch(error){message(error.message,true);}
 };
 $('[data-command]').oninput=()=>{$('[data-confirm]').checked=false;};
 $('[data-start]').onclick=async()=>{
  if(busy||closing||disposed||session.used||!link.connected)return;
  session.dispose();session=new ApduSession(link);sequence=null;snapshot=null;busy=true;refresh();message('Starting card session…');
  try{await session.start();if(!disposed&&!closing){message('');timer=setTimeout(poll,0);}}catch(error){if(!disposed&&!closing)message(error.message,true);}
  finally{busy=false;if(!disposed)refresh();}
 };
 const run=async(work)=>{
  if(busy||closing||disposed||!link.connected)return;clearTimer();busy=true;refresh();
  try{await work();if(!disposed&&!closing)message('Request accepted.');}catch(error){if(!disposed&&!closing)message(error.message,true);}
  finally{busy=false;if(!disposed&&!closing){refresh();timer=setTimeout(poll,0);}}
 };
 $('[data-send]').onclick=()=>{if(snapshot?.state!==4||!snapshot?.active)return;const command=$('[data-command]').value,confirmed=$('[data-confirm]').checked;$('[data-confirm]').checked=false;void run(()=>session.submit(command,confirmed));};
 $('[data-clear]').onclick=()=>run(async()=>{await session.clear();sequence=null;});
 const settle=async(closeAfter)=>{
  if(disposed||closing)return;closing=true;clearTimer();$('[data-confirm]').checked=false;refresh();message('Stopping card session…');
  try{
   const deadline=Date.now()+STOP_WAIT_MS;
   for(;;){const value=await session.stop();if(disposed)return;if(value)paint(value);if(!value||!value.active)break;if(Date.now()>=deadline)throw Error('Card session is still stopping. Retry Disconnect or Close.');await new Promise(resolve=>setTimeout(resolve,STOP_RETRY_MS));}
   message('Card session stopped.');if(closeAfter)dialog.close();
  }catch(error){if(!disposed)message(error.message,true);}
  finally{closing=false;if(!disposed)refresh();}
 };
 $('[data-reconnect]').onclick=async()=>{if(busy||closing||disposed)return;await settle(false);if(!disposed&&!closing&&!session.used&&link.connected)await $('[data-start]').onclick();};
 $('[data-stop]').onclick=()=>settle(false);$('[data-close]').onclick=()=>settle(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void settle(true);});
 const lost=()=>{closing=true;session.closing=true;clearTimer();refresh();message('Disconnected. Waiting for pending request…');void session.tail.then(()=>{if(!disposed)dialog.close();});};
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;session.dispose();session.closing=true;clearTimer();$('[data-command]').value='';$('[data-aid]').value='';$('[data-confirm]').checked=false;link.removeEventListener('disconnected',lost);dialog.remove();void session.tail.then(finish);},{once:true});
 document.body.append(dialog);dialog.showModal();refresh();await done;
}
