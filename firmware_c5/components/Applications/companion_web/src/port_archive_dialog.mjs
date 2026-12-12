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


import {confirmAction} from './confirmation.mjs';
import {PortArchiveSession} from './port_archive.mjs';
const POLL_MS=250,STORE='/sdcard/wifi/port_scans/',STATES=['OPEN','OPEN | FILTERED','FILTERED'];
export async function showPortArchives(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog port-scanner-dialog port-archive-dialog';
 dialog.innerHTML=`<div class="panel-head"><div><h2>Saved port scans</h2><p class="muted">microSD · networks → hosts → ports</p></div></div><div class="toolbar"><button data-back>Networks</button><span data-location></span></div><div class="scan-table"><table><thead data-heading></thead><tbody data-rows></tbody></table></div><div class="toolbar"><button data-prev>← Previous</button><span data-page></span><button data-next>Next →</button></div><p data-status role="status"></p><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector),session=new PortArchiveSession(link),stack=[];
 let request={kind:0},snapshot,timer,loading=false,closing=false,disposed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const status=message=>{$('[data-status]').textContent=message;};
 const controls=()=>{for(const name of ['back','prev','next','refresh'])$('[data-'+name+']').disabled=loading||closing||session.closing||session.active;
 $('[data-back]').disabled||=stack.length===0;$('[data-prev]').disabled||=!snapshot||snapshot.number===0;$('[data-next]').disabled||=!snapshot?.hasNext;};
 const fail=error=>{loading=false;status(error.message);$('[data-status]').classList.add('error');controls();};
 const cell=value=>{const node=document.createElement('td');node.textContent=value;return node;};
 const load=async next=>{
  if(loading||closing||disposed||session.active)return;
  request=next;loading=true;snapshot=null;controls();$('[data-rows]').replaceChildren();$('[data-status]').classList.remove('error');status(next.kind===4?'Deleting scan…':'Reading microSD…');
  try{await session.browse(next);if(!closing&&!disposed)await poll();}catch(error){if(!closing&&!disposed)fail(error);}
 };
 const render=page=>{
  snapshot=page;loading=false;request={...request,cursor:page.cursor,previous:false};
  const headings=request.kind===0?['Network / interval','Archive','Actions']:request.kind===1?['Host','Saved ports','Actions']:['Port','Protocol','State','Banner'];
  const heading=document.createElement('tr');for(const title of headings){const node=document.createElement('th');node.textContent=title;heading.append(node);}$('[data-heading]').replaceChildren(heading);
   $('[data-back]').textContent=request.kind===2?'← Hosts':'← Networks';
  $('[data-location]').textContent=request.kind===0?'All saved networks':request.kind===1?(request.label||request.path.slice(STORE.length)):[request.label,request.host.ip].filter(Boolean).join(' → ');
  const rows=$('[data-rows]');rows.replaceChildren();
  for(const item of page.rows){
   const row=document.createElement('tr');
   if(request.kind===0||request.kind===1){
    row.append(cell(request.kind===0?item.label:item.ip),cell(request.kind===0?item.file:String(item.count)));
    const actions=cell(''),open=document.createElement('button');open.textContent=request.kind===0?'View hosts':'View ports';
    open.onclick=()=>{if(loading||closing||session.active)return;if(request.kind===0&&!/^scan_[0-9a-fA-F_]+\.csv$/.test(item.file)){fail(new Error('Invalid archive filename.'));return;}stack.push({...request});void load(request.kind===0?{kind:1,path:STORE+item.file,label:item.label}:{kind:2,path:request.path,label:request.label,host:item});};actions.append(open);
    if(request.kind===0){const remove=document.createElement('button');remove.textContent='Delete';remove.onclick=async()=>{if(loading||closing||disposed||session.active)return;const original=snapshot;if(!await confirmAction(link,{title:'Delete saved scan?',message:'Delete saved scan '+item.label+'?',accept:'Delete scan'}))return;if(loading||closing||disposed||session.active||snapshot!==original||!Array.from(rows.children).includes(row))return;if(!/^scan_[0-9a-fA-F_]+\.csv$/.test(item.file)){fail(new Error('Invalid archive filename.'));return;}void load({kind:4,path:STORE+item.file});};actions.append(remove);}
    row.append(actions);
   }else row.append(cell(String(item.port)),cell(item.protocol?'UDP':'TCP'),cell(STATES[item.state]),cell(item.banner||'—'));
   Array.from(row.children).forEach((node,index)=>node.setAttribute('data-label',headings[index]));
   rows.append(row);
  }
  if(!page.rows.length){const row=document.createElement('tr'),empty=cell('No saved results.');empty.colSpan=headings.length;row.append(empty);rows.append(row);}
  $('[data-page]').textContent='Page '+(page.number+1);status(page.partial?'Partial archive: only complete records are shown.':'Saved results · '+page.total+' '+(request.kind===0?'scans':'records'));controls();
 };
 const poll=async()=>{
  try{const page=await session.page();if(closing||disposed)return;if(page.busy){timer=setTimeout(()=>void poll(),POLL_MS);return;}
   if(page.error)throw new Error('Cannot read archive (0x'+(page.error>>>0).toString(16)+').');
   if(page.kind===4){loading=false;stack.length=0;await load({kind:0});return;}render(page);
  }catch(error){if(!closing&&!disposed)fail(error);}
 };
 const close=async()=>{
  if(closing||disposed)return;closing=true;clearTimeout(timer);controls();$('[data-close]').disabled=true;status('Closing archive…');
  try{if(link.connected)await session.close();if(!disposed)dialog.close();}catch(error){if(!disposed){closing=false;fail(error);$('[data-close]').disabled=false;$('[data-close]').textContent='Retry close';}}
 };
 $('[data-back]').onclick=()=>{if(!loading&&!closing&&!session.active&&stack.length)void load(stack.pop());};
 $('[data-refresh]').onclick=()=>void load({...request,kind:request.kind===4?0:request.kind,path:request.kind===4?'':request.path});
 for(const [name,direction] of [['prev',-1],['next',1]])$('[data-'+name+']').onclick=()=>{if(loading||closing||session.active||!snapshot||(direction<0?snapshot.number===0:!snapshot.hasNext))return;void load({...request,number:snapshot.number+direction,cursor:direction>0?snapshot.nextCursor:snapshot.cursor,previous:direction<0&&request.kind===1});};
 $('[data-close]').onclick=()=>void close();dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 const lost=()=>dialog.close();link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;clearTimeout(timer);link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();void load(request);await done;
}
