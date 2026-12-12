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


import {EmvSession,emvStages,emvFields,emvLogFields} from './nfc_emv.mjs';
import {pickFile} from './file_picker.mjs';
const POLL_MS=700,STOP_WAIT_MS=8000,STOP_RETRY_MS=150;
const hex=bytes=>Array.from(bytes,value=>value.toString(16).padStart(2,'0').toUpperCase()).join(' ');
function fieldText(bytes,index){
 if(!bytes.length)return 'Unavailable';
 if([2,3,4].includes(index))return new TextDecoder().decode(bytes).replace(/\0.*$/s,'');
 if(index===9)return String(bytes[0]);
 if(index===0)return hex(bytes).replaceAll(' ','').replace(/F$/,'');
 return hex(bytes);
}
export async function showNfcEmv(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-protocol-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Bank-card inspector</h2><p class="muted">Read-only EMV · applications and metadata</p></div></div><p class="notice">Reads available application metadata and records; it does not run a payment. Native reads save each application on microSD. Partial results and save errors remain visible.</p><div class="toolbar"><button data-scan class="primary">Read card</button><button data-load>Open saved profile</button><button data-stop disabled>Stop</button></div><p data-status role="status">Place your card at the Highboy antenna.</p><p data-identity class="muted"></p><label>Application<select data-app disabled></select></label><p data-summary></p><div data-fields class="emv-fields"></div><h3 data-log-title hidden>Transaction records</h3><div data-logs></div><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 let session=new EmvSession(link),busy=false,closing=false,disposed=false,timer=null,snapshot=null,finish;
 const done=new Promise(resolve=>finish=resolve);
 const clearTimer=()=>{if(timer!==null)clearTimeout(timer);timer=null;};
 const message=(text,error=false)=>{$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const refresh=()=>{const locked=busy||closing||!link.connected,unresolved=session.used&&(!snapshot||snapshot.active);$('[data-scan]').disabled=locked||unresolved;$('[data-load]').disabled=locked||unresolved;$('[data-stop]').disabled=locked||!session.used;$('[data-app]').disabled=locked||(session.closing&&session.used)||!snapshot?.count||snapshot.active;$('[data-close]').disabled=closing;};
 const render=card=>{
  $('[data-summary]').textContent=[card.label||'EMV application',card.complete?'Read complete':'Partial / failed',`SW ${card.sw.toString(16).padStart(4,'0').toUpperCase()}`,`${card.records} records`,card.error?'Error 0x'+(card.error>>>0).toString(16):'',card.saved||'No saved filename'].filter(Boolean).join(' · ');
  const fields=$('[data-fields]');fields.replaceChildren();
  const add=(label,value)=>{const item=document.createElement('div');item.className='node-entry protocol-exchange';const title=document.createElement('span');title.className='muted';title.textContent=label;const content=document.createElement('p');content.textContent=value;item.append(title,content);fields.append(item);};
  add('AID',hex(card.aid));add('Application priority',String(card.priority));add('PDOL',`${card.pdolSize} bytes`);
  card.fields.forEach((value,index)=>add(emvFields[index],fieldText(value,index)));
  const logs=$('[data-logs]');logs.replaceChildren();$('[data-log-title]').hidden=!card.logs.length;
  card.logs.forEach((record,index)=>{const item=document.createElement('article');item.className='node-entry protocol-exchange';const title=document.createElement('h4');title.textContent=`Record ${index+1}`;const values=document.createElement('pre');values.className='protocol-details';values.textContent=record.map((value,field)=>emvLogFields[field]+': '+(hex(value)||'Unavailable')).join('\n');item.append(title,values);logs.append(item);});
 };
 const loadCard=async()=>{const card=await session.card(Number($('[data-app]').value));if(!disposed&&!closing)render(card);};
 const showApplications=async()=>{const select=$('[data-app]');select.replaceChildren();for(let index=0;index<snapshot.count;index++){const option=document.createElement('option');option.value=String(index);option.textContent=`Application ${index+1}`;select.append(option);}select.value='0';await loadCard();};
 const poll=async()=>{
  timer=null;if(disposed||closing||busy||!link.connected)return;busy=true;refresh();
  try{
   const value=await session.status();if(disposed||closing)return;snapshot=value;
   message(value.cancelled?'Inspection cancelled':emvStages[value.stage]+(value.error?' · error 0x'+(value.error>>>0).toString(16):''),!!value.error&&!value.cancelled);
   $('[data-identity]').textContent=`UID: ${hex(value.uid)||'—'} · PPSE SW: ${value.sw.toString(16).padStart(4,'0').toUpperCase()}`;
   if(value.active)timer=setTimeout(poll,POLL_MS);
   else if(value.count)await showApplications();
  }catch(error){if(!disposed&&!closing)message(error.message,true);}
  finally{busy=false;if(!disposed)refresh();}
 };
 const start=async(filename)=>{
  clearTimer();session.dispose();session=new EmvSession(link);snapshot=null;$('[data-app]').replaceChildren();$('[data-fields]').replaceChildren();$('[data-logs]').replaceChildren();$('[data-log-title]').hidden=true;$('[data-summary]').textContent='';$('[data-identity]').textContent='';
  message(filename?'Loading saved profile…':'Starting card inspection…');
  await session.start(filename);if(!disposed&&!closing)timer=setTimeout(poll,0);
 };
 const begin=async(fileMode)=>{
  if(busy||closing||disposed||!link.connected||(session.used&&(!snapshot||snapshot.active)))return;busy=true;refresh();
  try{let filename=null;if(fileMode){const file=await pickFile(link,{title:'Choose EMV profile',root:'/sdcard/nfc/dumps',extensions:['.nfc']});if(disposed||closing||!file)return;if(file.path!=='/sdcard/nfc/dumps/'+file.name)throw Error('Choose a profile directly inside /sdcard/nfc/dumps.');filename=file.name;}if(!disposed&&!closing)await start(filename);}
  catch(error){if(!disposed&&!closing)message(error.message,true);}finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-scan]').onclick=()=>begin(false);$('[data-load]').onclick=()=>begin(true);
 $('[data-app]').onchange=async()=>{if(busy||closing||disposed||snapshot?.active||!snapshot?.count)return;busy=true;refresh();try{await loadCard();}catch(error){if(!disposed&&!closing)message(error.message,true);}finally{busy=false;if(!disposed)refresh();}};
 const settle=async(closeAfter)=>{
  if(disposed||closing)return;let showResults=false;closing=true;clearTimer();refresh();message('Stopping inspection…');
  try{const deadline=Date.now()+STOP_WAIT_MS;for(;;){const value=await session.stop();if(disposed)return;if(value)snapshot=value;if(!value||!value.active)break;if(Date.now()>=deadline)throw Error('Inspection is still stopping. Retry Stop or Close.');await new Promise(resolve=>setTimeout(resolve,STOP_RETRY_MS));}message('Inspection stopped.');if(closeAfter)dialog.close();else showResults=!!snapshot?.count;}
  catch(error){if(!disposed)message(error.message,true);}finally{closing=false;if(!disposed)refresh();}
  if(showResults&&!disposed&&link.connected){busy=true;refresh();try{await showApplications();}catch(error){if(!disposed)message(error.message,true);}finally{busy=false;if(!disposed)refresh();}}
 };
 $('[data-stop]').onclick=()=>settle(false);$('[data-close]').onclick=()=>settle(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void settle(true);});
 const lost=()=>{closing=true;session.closing=true;clearTimer();refresh();message('Disconnected. Waiting for pending request…');void session.tail.then(()=>{if(!disposed)dialog.close();});};
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;session.dispose();session.closing=true;clearTimer();link.removeEventListener('disconnected',lost);$('[data-fields]').replaceChildren();$('[data-logs]').replaceChildren();dialog.remove();void session.tail.then(finish);},{once:true});
 document.body.append(dialog);dialog.showModal();refresh();await done;
}
