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

import {NfcCatalogSession,catalogKinds} from './nfc_catalog.mjs';

export async function pickCompatibleNFC(link,card){
 const session=new NfcCatalogSession(link,card.record),dialog=document.createElement('dialog');
 dialog.className='editor-dialog nfc-library-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Compatible NFC captures</h2><p data-card class="muted"></p></div></div><p class="notice">Choose a complete capture matching this card. You can review it before starting emulation.</p><div data-files class="nfc-library-cards"></div><p data-status role="status"></p><div class="dialog-actions"><button data-previous disabled>Previous</button><button data-next disabled>Next</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-card]').textContent=`${card.name||'Unnamed card'} · ${card.protocol} · ${card.uid}`;
 let busy=false,closing=false,disposed=false,timer,finish,chosen=null,cursor=0,next=0,more=false;const history=[];
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{$('[data-next]').disabled=busy||closing||session.closing||!more;$('[data-previous]').disabled=busy||closing||session.closing||!history.length;$('[data-close]').disabled=closing;for(const button of $('[data-files]').children)button.disabled=busy||closing||session.closing||button.dataset.unavailable==='true';};
 const close=async selection=>{
  if(closing||disposed)return;closing=true;clearTimeout(timer);controls();$('[data-status]').textContent='Releasing capture catalog…';
  try{await session.close();chosen=selection||null;disposed=true;dialog.close();}
  catch(error){closing=false;$('[data-status]').textContent=error.message+' Retry Close.';controls();}
 };
 const poll=async()=>{
  if(closing||disposed)return;
  try{const result=await session.status();if(closing||disposed)return;
   if(result.running){timer=setTimeout(()=>void poll(),250);return;}
   if(result.error)throw Error('Cannot inspect SD captures (0x'+(result.error>>>0).toString(16)+').');
   if(result.more&&result.cursor<=cursor)throw Error('Catalog did not advance. Close and retry.');
   next=result.cursor;more=result.more;$('[data-files]').replaceChildren();
   for(const file of result.files){const button=document.createElement('button');button.className='nfc-library-card';button.dataset.unavailable=String(!file.loadable);const name=document.createElement('strong'),hint=document.createElement('span');name.textContent=file.name;hint.textContent=file.loadable?'Open load screen →':'Rename this file to at most 109 UTF-8 bytes before loading';button.append(name,hint);button.onclick=()=>{if(!busy&&!closing&&file.loadable)void close({name:file.name,kind:catalogKinds.get(card.record[33]),record:card.record.slice()});};$('[data-files]').append(button);}
   $('[data-status]').textContent=result.files.length?`${result.files.length} compatible captures on this page`:(more?'No matches in this batch. Continue searching.':'No more compatible captures found.');
   if(result.rejected)$('[data-status]').textContent+=` · ${result.rejected} files not accepted by this protocol`;
   $('[data-next]').textContent=result.files.length?'Next':'Continue search';busy=false;controls();
  }catch(error){if(!closing&&!disposed){busy=false;more=false;$('[data-status]').textContent=error.message;controls();}}
 };
 const load=async position=>{
  if(busy||closing||disposed)return;busy=true;cursor=position;more=false;controls();$('[data-files]').replaceChildren();$('[data-status]').textContent='Inspecting profiles on Highboy…';
  try{await session.batch(cursor);if(!closing&&!disposed)await poll();}
  catch(error){if(!closing&&!disposed){busy=false;$('[data-status]').textContent=error.message;controls();}}
 };
 $('[data-next]').onclick=()=>{if(!busy&&!closing&&more){history.push(cursor);void load(next);}};
 $('[data-previous]').onclick=()=>{if(!busy&&!closing&&history.length)void load(history.pop());};
 $('[data-close]').onclick=()=>void close();dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 const disconnected=()=>void close();link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{disposed=true;clearTimeout(timer);link.removeEventListener?.('disconnected',disconnected);dialog.remove();finish(chosen);},{once:true});
 document.body.append(dialog);dialog.showModal();void load(0);return done;
}
