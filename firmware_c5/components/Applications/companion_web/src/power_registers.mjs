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

const REGISTER_NAMES=['Input current / HIZ','Input offset','ADC / ICO control','Power control','Charge current','Precharge / termination','Charge voltage','Timer / watchdog','Compensation / thermal','Miscellaneous control','Boost settings','Status','Live fault','Input voltage limit','Battery ADC','System ADC','TS ADC','VBUS ADC','Charge current ADC','DPM status','Part / revision'];
export function parsePowerRegisters(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==27||bytes[0]!==1)throw Error('Invalid charger register response.');
 const error=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getInt32(1,true);
 if(error){if(bytes[5]!==0)throw Error('Invalid failed register response.');throw Error('Charger read failed (0x'+(error>>>0).toString(16)+').');}
 if(bytes[5]!==21)throw Error('Incomplete charger registers.');
 return {registers:bytes.slice(6),ts:21+(bytes[22]&0x7f)*.465};
}
export async function showPowerRegisters(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Charger registers</h2><p>BQ25896 · read-only diagnostic</p></div></div><dl data-fields class="details"></dl><p data-status role="status">Reading charger registers…</p><p class="hint">Raw registers are not a fresh ADC measurement or battery temperature. Reading faults follows the native driver: the fault row reports the second, live read.</p><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closing=false,closed=false,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for device query…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closing=true;closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 const load=async()=>{if(pending||closing)return;pending=true;$('[data-refresh]').disabled=true;$('[data-fields]').replaceChildren();$('[data-status]').textContent='Reading charger registers…';$('[data-status]').classList.remove('error');
  try{
   const bytes=await link.command(0,0x83);if(closing)return;const info=parsePowerRegisters(bytes);
   const fields=Array.from(info.registers,(value,index)=>['REG '+index.toString(16).padStart(2,'0').toUpperCase()+' · '+REGISTER_NAMES[index],'0x'+value.toString(16).padStart(2,'0').toUpperCase()+' · '+value.toString(2).padStart(8,'0')]);
   fields.unshift(['TS / REGN ratio',info.ts.toFixed(3)+'% · board sensor input']);
   for(const [name,value] of fields){
    const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);
   }
   $('[data-status]').textContent='Charger register snapshot updated.';
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;if(closing){if(!closed)dialog.close();else finish();}else $('[data-refresh]').disabled=false;}
 };
 $('[data-refresh]').onclick=load;document.body.append(dialog);dialog.showModal();await load();await done;
}
