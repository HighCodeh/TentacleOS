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

import {parseDiagnostics} from './diagnostics.mjs';
import {showC5Maintenance} from './restart.mjs';

export function parseFirmwareState(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length<5||bytes[1]>1||bytes[2]!==1||(bytes[0]>100&&bytes[0]!==255))throw Error('Invalid device status.');
 const p4Length=bytes[3],c5Offset=4+p4Length;
 if(!p4Length||p4Length>31||c5Offset>=bytes.length)throw Error('Invalid P4 firmware version.');
 const c5Length=bytes[c5Offset];
 if(c5Length>31||c5Offset+1+c5Length!==bytes.length)throw Error('Invalid C5 firmware version.');
 const decode=part=>{const value=new TextDecoder('utf-8',{fatal:true}).decode(part).replace(/\0$/, '');if(/[\x00-\x1f\x7f]/.test(value))throw Error('Invalid firmware version text.');return value;};
 const p4=decode(bytes.subarray(4,c5Offset)),c5=decode(bytes.subarray(c5Offset+1));
 if(!p4)throw Error('Missing P4 firmware version.');
 return {p4,c5,battery:bytes[0]===255?null:bytes[0],charging:!!bytes[1]};
}
export async function showC5Status(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog c5-status-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>C5 status</h2><p>Co-processor firmware and SPI link</p></div></div><dl data-fields class="details"></dl><p data-status role="status">Checking the C5 link…</p><p class="hint">Refresh queries the installed firmware through the P4. It does not reboot or reset the co-processor.</p><div class="toolbar"><button data-sync>Sync link…</button><button data-reboot>Restart C5…</button><button data-download>ROM bootloader…</button><button data-console>C5 log console…</button><button data-update>Update C5 from SD…</button></div><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closing=false,closed=false,finish,selectedAction=null;const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{for(const action of ['sync','reboot','download','console','update'])$('[data-'+action+']').disabled=pending||closing||!link.connected;};
 const close=()=>{closing=true;controls();if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for device query…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closing=true;closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 for(const action of ['sync','reboot','download','console','update'])$('[data-'+action+']').onclick=()=>{if(pending||closing||!link.connected)return;selectedAction=action;close();};
 const load=async()=>{if(pending||closing)return;pending=true;controls();$('[data-refresh]').disabled=true;$('[data-fields]').replaceChildren();$('[data-status]').textContent='Checking the C5 link…';$('[data-status]').classList.remove('error');
  try{
   const bytes=await link.command(0,0x46);if(closing)return;const info=parseFirmwareState(bytes);
   const metrics=await link.command(0,0x61);if(closing)return;const diagnostic=parseDiagnostics(metrics);
   for(const [name,value] of [['SPI link',diagnostic.c5Alive?'Alive':'Down'],['C5 firmware',info.c5||'Unavailable'],['Expected firmware',info.p4],['Version match',info.c5?(info.c5===info.p4?'Matches':'Different versions'):'Could not check']]){
    const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);
   }
   $('[data-status]').textContent='C5 information updated.';
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;controls();if(closing){if(!closed)dialog.close();else finish();}else $('[data-refresh]').disabled=false;}
 };
 $('[data-refresh]').onclick=load;document.body.append(dialog);dialog.showModal();await load();await done;
 if(selectedAction&&link.connected)await showC5Maintenance(link,selectedAction);
}
