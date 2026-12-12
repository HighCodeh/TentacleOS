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

const FIRST=0x08,LAST=0x77,BATCH=4,NOT_FOUND=0x105;
export function parseI2cBatch(bytes,first,count){
 if(!(bytes instanceof Uint8Array)||bytes.length!==19||bytes[0]!==1||bytes[1]!==first||bytes[2]!==count||count<1||count>BATCH||first<FIRST||first+count-1>LAST)throw Error('Invalid I²C scan response.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 return Array.from({length:count},(_,i)=>({address:first+i,error:view.getInt32(3+i*4,true)}));
}
export async function showI2cScan(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Board I²C scan</h2><p>On-board bus · addresses 0x08–0x77</p></div></div><progress data-progress max="112" value="0"></progress><dl data-fields class="details"></dl><p data-status role="status">Ready to scan.</p><p class="hint">Lists responding addresses and bus errors. An address alone does not identify a device model.</p><div class="dialog-actions"><button data-start>Start scan</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s);let pending=false,cancelled=false,closing=false,closed=false,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;cancelled=true;if(!pending)dialog.close();else $('[data-status]').textContent='Finishing current probe batch…';};
 const disconnect=()=>{closing=true;cancelled=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnect);
 dialog.addEventListener('cancel',e=>{e.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;closing=true;cancelled=true;link.removeEventListener?.('disconnected',disconnect);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;$('[data-stop]').onclick=()=>{cancelled=true;$('[data-stop]').disabled=true;$('[data-status]').textContent='Stopping after current batch…';};
 $('[data-start]').onclick=async()=>{
  if(pending||closing)return;pending=true;cancelled=false;let checked=0,found=0,errors=0;
  $('[data-start]').disabled=true;$('[data-stop]').disabled=false;$('[data-fields]').replaceChildren();$('[data-progress]').value=0;
  try{
   for(let first=FIRST;first<=LAST&&!cancelled;first+=BATCH){
    const count=Math.min(BATCH,LAST-first+1);$('[data-status]').textContent='Checking 0x'+first.toString(16).toUpperCase()+'…';
    const bytes=await link.command(0,0x84,new Uint8Array([first,count]));if(closing)break;
    for(const item of parseI2cBatch(bytes,first,count)){
     checked++;if(item.error===NOT_FOUND)continue;if(item.error===0)found++;else errors++;
     const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent='0x'+item.address.toString(16).padStart(2,'0').toUpperCase();dd.textContent=item.error===0?'Responding':item.error===0x107?'Bus timeout':'Error 0x'+(item.error>>>0).toString(16);row.append(dt,dd);$('[data-fields]').append(row);
    }
    $('[data-progress]').value=checked;
   }
   if(!closing)$('[data-status]').textContent=(cancelled?'Stopped':'Complete')+' · '+checked+'/112 checked · '+found+' responding · '+errors+' errors';
  }catch(error){if(!closing)$('[data-status]').textContent=error.message;}
  finally{pending=false;$('[data-stop]').disabled=true;if(closing){if(!closed)dialog.close();else finish();}else $('[data-start]').disabled=false;}
 };
 document.body.append(dialog);dialog.showModal();await done;
}
