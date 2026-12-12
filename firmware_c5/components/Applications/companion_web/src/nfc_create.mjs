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


import {NfcProtocolSession} from './nfc_protocol.mjs';

export function showNfcCreate(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-protocol-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Create Type 4 application</h2><p class="muted">Native NDEF application creation</p></div></div><p class="notice">Use a compatible card that you own. This creates the native NDEF application; existing applications are not erased. An error or cancellation can leave creation incomplete. Keep the card at the antenna until the result appears.</p><label class="check"><input data-confirm type="checkbox">I want to create the NDEF application on this card</label><div class="toolbar"><button data-start class="primary" disabled>Create application</button><button data-stop disabled>Stop</button></div><h3 data-heading>Ready</h3><div data-lines></div><p data-status role="status">Confirm before starting.</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector),session=new NfcProtocolSession(link);
 let busy=false,closing=false,disposed=false,timer,finish;
 const done=new Promise(resolve=>finish=resolve);
 const refresh=()=>{$('[data-confirm]').disabled=busy||closing||session.used||!!session.ticket;$('[data-start]').disabled=busy||closing||session.used||!!session.ticket||!$('[data-confirm]').checked;$('[data-stop]').disabled=busy||closing||!session.used;$('[data-close]').disabled=closing;};
 const fail=error=>{if(disposed)return;$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');refresh();};
 const render=result=>{$('[data-status]').classList.remove('error');if(result.error||result.state===3)$('[data-status]').classList.add('error');$('[data-heading]').textContent=result.heading||'Type 4 application';const rows=result.lines.map(text=>{const row=document.createElement('p');row.textContent=text;return row;});$('[data-lines]').replaceChildren(...rows);$('[data-status]').textContent=['Ready','Creating application…','Application created','Creation failed — check the card before retrying','Creation stopped — check the card'][result.state];if(result.error)$('[data-status]').textContent+=' (0x'+(result.error>>>0).toString(16)+')';};
 const poll=async()=>{if(disposed||closing)return;busy=true;refresh();try{const result=await session.status();if(disposed||closing)return;render(result);if(result.running)timer=setTimeout(poll,250);}catch(error){if(!disposed&&!closing)fail(error);}finally{busy=false;if(!disposed)refresh();}};
 const settle=async(close)=>{
  if(disposed||closing)return;closing=true;clearTimeout(timer);refresh();$('[data-status]').textContent='Stopping NFC operation…';
  try{
   const deadline=Date.now()+10000;
   for(;;){
    if(disposed)return;
    const result=await session.stop();if(disposed)return;
    if(result)render(result);
    if(!result||!result.running)break;
    if(Date.now()>=deadline)throw Error('NFC is still stopping. Retry Stop or Close.');
    await new Promise(resolve=>setTimeout(resolve,100));
   }
   if(close){dialog.close();return;}closing=false;refresh();
  }
  catch(error){if(!disposed){closing=false;fail(error);}}
 };
 $('[data-confirm]').onchange=refresh;
 $('[data-start]').onclick=async()=>{if(busy||closing||disposed||session.used||session.ticket||!$('[data-confirm]').checked)return;busy=true;refresh();$('[data-confirm]').checked=false;$('[data-status]').classList.remove('error');$('[data-status]').textContent='Starting creation…';try{await session.createType4(true);if(!disposed&&!closing)timer=setTimeout(poll,0);}catch(error){if(!disposed&&!closing)fail(error);}finally{busy=false;if(!disposed)refresh();}};
 $('[data-stop]').onclick=()=>settle(false);$('[data-close]').onclick=()=>settle(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void settle(true);});
 const lost=()=>{closing=true;clearTimeout(timer);refresh();$('[data-confirm]').checked=false;void session.tail.then(()=>{if(!disposed)dialog.close();});};
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;clearTimeout(timer);link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();refresh();return done;
}
