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

export function parseIdentity(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==43||bytes[0]!==1)throw Error('Invalid device identity.');
 const model=bytes.subarray(11),end=model.indexOf(0);if(end<1)throw Error('Invalid device model.');
 return {model:new TextDecoder().decode(model.subarray(0,end)),mac:Array.from(bytes.subarray(1,7),value=>value.toString(16).padStart(2,'0').toUpperCase()).join(':'),uptime:new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getUint32(7,true)};
}
export async function showIdentity(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>About Highboy</h2><p>Device identity reported by the P4</p></div></div><dl data-fields class="details"></dl><p data-status role="status">Reading device identity…</p><p class="hint">Copyright © 2025 HIGH CODE LLC · TentacleOS</p><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closing=false,closed=false,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for device query…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closing=true;closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 const load=async()=>{if(pending||closing)return;pending=true;$('[data-refresh]').disabled=true;$('[data-fields]').replaceChildren();$('[data-status]').textContent='Reading device identity…';$('[data-status]').classList.remove('error');
  try{
   const bytes=await link.command(0,0x79);if(closing)return;const info=parseIdentity(bytes);
   const uptime=`${Math.floor(info.uptime/3600)}h ${Math.floor(info.uptime/60)%60}m ${info.uptime%60}s`;
   for(const [name,value] of [['Model',info.model],['Processor','ESP32-P4'],['Device ID',info.mac],['Uptime',uptime]]){
    const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);
   }
   $('[data-status]').textContent='Device information updated.';
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;if(closing){if(!closed)dialog.close();else finish();}else $('[data-refresh]').disabled=false;}
 };
 $('[data-refresh]').onclick=load;document.body.append(dialog);dialog.showModal();await load();await done;
}
