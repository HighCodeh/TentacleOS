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

export function parseFlashInfo(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==21||bytes[0]!==1)throw Error('Invalid internal storage response.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),error=view.getInt32(1,true),total=view.getBigUint64(5,true),used=view.getBigUint64(13,true);
 if(total>BigInt(Number.MAX_SAFE_INTEGER)||used>total||(!error&&total===0n))throw Error('Invalid internal storage capacity.');
 return {error,total:Number(total),used:Number(used)};
}
export async function showFlashInfo(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Internal flash storage</h2><p>Assets filesystem on the P4</p></div></div><dl data-fields class="details"></dl><progress data-usage max="100" value="0" hidden></progress><p data-status role="status">Reading storage…</p><p class="hint">This is the assets filesystem, not the complete flash chip or OTA slots.</p><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closing=false,closed=false,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for storage query…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closing=true;closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 const load=async()=>{if(pending||closing)return;pending=true;$('[data-refresh]').disabled=true;$('[data-fields]').replaceChildren();$('[data-usage]').hidden=true;$('[data-status]').textContent='Reading storage…';$('[data-status]').classList.remove('error');
  try{
   const bytes=await link.command(0,0x74,Uint8Array.of(1));if(closing)return;const info=parseFlashInfo(bytes);
   const format=value=>(value/1024**2).toFixed(2)+' MiB';
   for(const [name,value] of [['Partition','assets'],['Filesystem','LittleFS'],['Capacity',!info.error?format(info.total):'Unavailable'],['Used',!info.error?format(info.used):'Unavailable'],['Free',!info.error?format(info.total-info.used):'Unavailable']]){
    const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);
   }
   if(info.error)throw Error('Internal capacity query failed (0x'+(info.error>>>0).toString(16)+').');
   if(!info.error){$('[data-usage]').value=100*info.used/info.total;$('[data-usage]').hidden=false;}
   $('[data-status]').textContent='Internal storage information updated.';
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;if(closing){if(!closed)dialog.close();else finish();}else $('[data-refresh]').disabled=false;}
 };
 $('[data-refresh]').onclick=load;document.body.append(dialog);dialog.showModal();await load();await done;
}
