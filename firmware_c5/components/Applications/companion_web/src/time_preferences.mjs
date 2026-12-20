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

const CATEGORY=0x17;
const VERSION=1;
const STATUS=1,SAVE=2,SYNC=3,CATALOG=4,RELOAD=5;
const STATUS_SIZE=68,MAX_POLLS=132,POLL_MS=500,CATALOG_PAGE=8,NAME_MAX=40;
const decoder=new TextDecoder('utf-8',{fatal:true});
const pause=ms=>new Promise(resolve=>setTimeout(resolve,ms));

export function parseTimePreferences(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==STATUS_SIZE||bytes[0]!==VERSION||(bytes[1]&~63))throw Error('Invalid clock settings response.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),text=bytes.subarray(28),end=text.indexOf(0);
 if(end<0||text.subarray(end).some(value=>value!==0))throw Error('Invalid local clock text.');
 const localTime=decoder.decode(text.subarray(0,end));
 if(localTime!==''&&!/^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$/.test(localTime))throw Error('Invalid local clock value.');
 if(localTime!==''){
  const stamp=localTime.replace(' ','T'),date=new Date(stamp+'Z');
  if(!Number.isFinite(date.getTime())||date.toISOString().slice(0,19)!==stamp||stamp<'2025-01-01T00:00:00'||stamp>'2099-12-31T23:59:59')throw Error('Invalid local clock date.');
 }
 return {ready:!!(bytes[1]&1),busy:!!(bytes[1]&2),automatic:!!(bytes[1]&4),connected:!!(bytes[1]&8),
  ntp:!!(bytes[1]&16),synchronized:!!(bytes[1]&32),region:bytes[2],zone:bytes[3],
  ticket:view.getUint32(4,true),completed:view.getUint32(8,true),error:view.getInt32(12,true),
  networkError:view.getInt32(16,true),age:view.getUint32(20,true),stackMinimum:view.getUint32(24,true),localTime};
}
export function parseTimeCatalog(bytes,kind,offset){
 if(!(bytes instanceof Uint8Array)||bytes.length<5||bytes[0]!==VERSION||bytes[1]!==kind||
  bytes[3]!==offset||bytes[2]===0||offset>=bytes[2]||bytes[4]===0||bytes[4]>CATALOG_PAGE||offset+bytes[4]>bytes[2])throw Error('Invalid clock catalog.');
 const items=[];let cursor=5;
 for(let index=0;index<bytes[4];index++){
  if(cursor+3>bytes.length)throw Error('Truncated clock catalog.');
  const id=bytes[cursor++],region=bytes[cursor++],length=bytes[cursor++];
  if(id!==offset+index||length===0||length>NAME_MAX||cursor+length>bytes.length)throw Error('Invalid clock catalog entry.');
  const name=decoder.decode(bytes.subarray(cursor,cursor+length));cursor+=length;
  if(/[\x00-\x1f\x7f]/.test(name))throw Error('Invalid clock catalog name.');
  items.push({id,region,name});
 }
 if(cursor!==bytes.length)throw Error('Trailing clock catalog data.');
 return {items,total:bytes[2],next:offset+items.length};
}

export class TimePreferencesSession{
 constructor(link,{wait=pause}={}){
  this.link=link;this.wait=wait;this.closed=false;this.retired=false;this.pending=null;this.state=null;this.regions=[];this.zones=[];
  this.disconnected=()=>{this.retired=true;this.state=null;};link.addEventListener?.('disconnected',this.disconnected);
 }
 current(){return !this.closed&&!this.retired&&this.link.connected!==false;}
 async command(op,bytes=new Uint8Array()){
  if(!this.current())throw Error('Clock settings session ended.');
  const response=await this.link.command(CATEGORY,op,bytes);
  if(!this.current())throw Error('Clock settings session ended.');
  return response;
 }
 async run(work){
  if(this.pending)throw Error('A clock operation is already pending.');
  if(!this.current())throw Error('Clock settings session ended.');
  const task=Promise.resolve().then(work);this.pending=task;
  try{return await task;}catch(error){this.state=null;throw error;}finally{if(this.pending===task)this.pending=null;}
 }
 validate(state){
  if(!this.regions.some(item=>item.id===state.region)||!this.zones.some(item=>item.id===state.zone))throw Error('Clock selection is missing from its catalog.');
  this.state=state;return state;
 }
 async catalog(kind){
  const items=[];let offset=0,total;
  do{
   const page=parseTimeCatalog(await this.command(CATALOG,Uint8Array.of(kind,offset)),kind,offset);
   if(total!==undefined&&page.total!==total)throw Error('Clock catalog changed while reading.');
   total=page.total;items.push(...page.items);offset=page.next;
  }while(offset<total);
  return items;
 }
 load(){return this.run(async()=>{
  const regions=await this.catalog(0),zones=await this.catalog(1);
  if(zones.some(zone=>!regions.some(region=>zone.region===region.id)))throw Error('Invalid clock catalog region.');
  this.regions=regions;this.zones=zones;
  return this.validate(parseTimePreferences(await this.command(STATUS)));
 });}
 reload(){return this.run(async()=>{
  this.regions=await this.catalog(0);this.zones=await this.catalog(1);
  return this.mutate(RELOAD,new Uint8Array());
 });}
 read(){return this.run(async()=>this.validate(parseTimePreferences(await this.command(STATUS))));}
 update(preferences){return this.run(async()=>{
  if(!this.state?.ready||this.state.busy)throw Error('Read available clock settings before saving.');
  if(typeof preferences.automatic!=='boolean'||!this.regions.some(item=>item.id===preferences.region)||!this.zones.some(item=>item.id===preferences.zone))throw Error('Choose a valid region and time zone.');
  return this.mutate(SAVE,Uint8Array.of(VERSION,+preferences.automatic,preferences.region,preferences.zone));
 });}
 synchronize(){return this.run(async()=>{
  if(!this.state?.ready||this.state.busy||!this.state.automatic)throw Error('Enable automatic NTP before synchronizing.');
  return this.mutate(SYNC,new Uint8Array());
 });}
 async mutate(op,payload){
  const before=this.state?.ticket;
  this.state=null;
  let state=parseTimePreferences(await this.command(op,payload));
  const ticket=state.ticket;
  if(ticket===0||ticket===before)throw Error('Clock request was not acknowledged. Refresh its status.');
  for(let poll=0;poll<MAX_POLLS;poll++){
   this.validate(state);
   if(state.ticket!==ticket)throw Error('Clock request was replaced by another client.');
   if(!state.busy&&state.completed===ticket){
    if(state.error!==0)throw Error('Clock request failed ('+state.error+').');
    return state;
   }
   await this.wait(POLL_MS);
   state=parseTimePreferences(await this.command(STATUS));
  }
  throw Error('Clock request is still pending. Refresh its status before another change.');
 }
 async close(){this.closed=true;try{await this.pending;}catch{}finally{this.link.removeEventListener?.('disconnected',this.disconnected);}}
}

export async function showTimePreferences(link,options={}){
 const session=new TimePreferencesSession(link,options),dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Date & time</h2><p>Local display time · UTC authentication codes</p></div></div><div class="form"><output data-local class="clock-value">—</output><p data-clock-state role="status">Reading clock…</p><label class="check"><input data-auto type="checkbox" disabled> Synchronize automatically with NTP</label><label>Region<select data-region disabled></select></label><label>Time zone<select data-zone disabled></select></label><div class="toolbar"><button data-save class="primary" disabled>Save preferences</button><button data-sync disabled>Synchronize now</button></div></div><p class="notice">NTP uses an existing Wi-Fi connection. Region selects a nearby server pool; the time zone only changes displayed time. Saved credentials do not depend on the selected zone.</p><p data-status role="status">Loading settings…</p><div class="dialog-actions"><button data-reload>Reload</button><button data-manual>Set UTC manually…</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closing=false,closed=false,timer=null,intent,finish;
 const done=new Promise(resolve=>finish=resolve);
 function controls(){
  const enabled=!pending&&!closing&&session.state?.ready&&!session.state.busy;
  for(const name of ['auto','region','zone','save'])$('[data-'+name+']').disabled=!enabled;
  $('[data-sync]').disabled=!enabled||!session.state?.automatic;
  $('[data-reload]').disabled=pending||closing;
  $('[data-manual]').disabled=pending||closing;
 }
 function zones(selected){
  const region=Number($('[data-region]').value),select=$('[data-zone]');select.replaceChildren();
  for(const entry of session.zones.filter(item=>item.region===region||item.id===0||item.id===selected)){
   const option=document.createElement('option');option.value=String(entry.id);option.textContent=entry.name;select.append(option);
  }
  select.value=String(selected??0);
 }
 function populate(state){
  const select=$('[data-region]');select.replaceChildren();
  for(const entry of session.regions){const option=document.createElement('option');option.value=String(entry.id);option.textContent=entry.name;select.append(option);}
  select.value=String(state.region);$('[data-auto]').checked=state.automatic;zones(state.zone);
 }
 function paint(state){
  $('[data-local]').textContent=state.localTime||'—';
  $('[data-clock-state]').textContent=state.busy?'Applying clock request…':!state.ready?'Clock settings are unavailable.':!state.synchronized?'Clock needs synchronization':state.automatic&&!state.connected?'Clock set · waiting for Wi-Fi':'Clock synchronized';
 }
 async function perform(work,{populateForm=false,message=''}={}){
  if(pending||closing)return;pending=true;clearTimeout(timer);timer=null;controls();
  try{
   const state=await work();if(closing)return;
   paint(state);if(populateForm)populate(state);
   $('[data-status]').textContent=message||(!state.connected&&state.automatic?'Connect Highboy to Wi-Fi for automatic time.':'Settings loaded.');
   $('[data-status]').classList.remove('error');
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{
   pending=false;controls();
   if(closing){if(!closed)dialog.close();else finish(intent);}
   else if(session.state)timer=setTimeout(()=>perform(()=>session.read()),1000);
  }
 }
 const close=()=>{if(closing)return;closing=true;clearTimeout(timer);timer=null;void session.close();controls();if(!pending)dialog.close();};
 const disconnected=()=>{intent=undefined;close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;closing=true;clearTimeout(timer);link.removeEventListener?.('disconnected',disconnected);dialog.remove();void session.close();if(!pending)finish(intent);},{once:true});
 $('[data-region]').onchange=()=>{if(!pending&&!closing)zones(Number($('[data-zone]').value));};
 $('[data-save]').onclick=()=>perform(()=>session.update({automatic:$('[data-auto]').checked,region:Number($('[data-region]').value),zone:Number($('[data-zone]').value)}),{populateForm:true,message:'Clock preferences saved.'});
 $('[data-sync]').onclick=()=>perform(()=>session.synchronize(),{message:'Clock synchronized from NTP.'});
 $('[data-reload]').onclick=()=>perform(()=>session.reload(),{populateForm:true});
 $('[data-manual]').onclick=()=>{if(!pending&&!closing){intent='manual';close();}};
 $('[data-close]').onclick=close;
 document.body.append(dialog);dialog.showModal();
 await perform(()=>session.load(),{populateForm:true});
 return await done;
}
