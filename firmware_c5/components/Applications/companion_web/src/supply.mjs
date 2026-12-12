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

export function parseSupply(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==22||bytes[0]!==1||bytes[3]!==0)throw Error('Invalid supply response.');
 const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),flags=bytes[1],valid=!!(flags&1),adc=valid&&!!(flags&2);
 if(!valid&&(flags||bytes.slice(2,18).some(x=>x!==0)))throw Error('Invalid unavailable supply response.');
 return {valid,adc,source:valid?bytes[2]:null,powerGood:valid?!!(flags&4):null,otg:valid?!!(flags&8):null,currentDpm:valid?!!(flags&16):null,voltageDpm:valid?!!(flags&32):null,thermal:valid?!!(flags&64):null,hiz:valid?!!(flags&128):null,input:valid?v.getUint16(4,true):null,effective:valid?v.getUint16(6,true):null,vbus:adc?v.getUint16(8,true):null,vsys:adc?v.getUint16(10,true):null,vindpm:valid?v.getUint16(12,true):null,boostCurrent:valid?v.getUint16(14,true):null,boostVoltage:valid?v.getUint16(16,true):null,age:v.getUint32(18,true)};
}
export function supplyRows(info){
 const unit=(value,suffix)=>value===null?'Unavailable':value+' '+suffix,yes=value=>value===null?'Unavailable':value?'Yes':'No';
 const sources={0:'Unknown / none',1:'USB host',2:'Adapter',7:'OTG output'};
 return [['Input source',info.source===null?'Unavailable':sources[info.source]||'Source code '+info.source],['External power good',yes(info.powerGood)],['USB input limit',unit(info.input,'mA')],['Effective input limit',unit(info.effective,'mA')],['VBUS voltage',unit(info.vbus,'mV')],['System voltage',unit(info.vsys,'mV')],['Input voltage threshold',unit(info.vindpm,'mV')],['Current limiting active',yes(info.currentDpm)],['Voltage limiting active',yes(info.voltageDpm)],['Charger thermal regulation',yes(info.thermal)],['Input isolated (HIZ)',yes(info.hiz)],['OTG output enabled',yes(info.otg)],['Configured boost voltage',unit(info.boostVoltage,'mV')],['Configured boost current limit',unit(info.boostCurrent,'mA')],['Reading age',info.age===0xffffffff?'Unknown':(info.age/1000).toFixed(1)+' s']];
}
export async function showSupply(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Power supply</h2><p>Cached charger and USB supply information</p></div></div><dl data-fields class="details"></dl><p data-status role="status">Reading power supply…</p><p class="hint">Uses the native battery service snapshot. Boost limits are programmed settings, not measured output current. Charger thermal regulation is not a battery temperature reading.</p><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let pending=false,closing=false,closed=false,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for device query…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closing=true;closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 const load=async()=>{if(pending||closing)return;pending=true;$('[data-refresh]').disabled=true;$('[data-fields]').replaceChildren();$('[data-status]').textContent='Reading power supply…';$('[data-status]').classList.remove('error');
  try{
   const bytes=await link.command(0,0x85);if(closing)return;const info=parseSupply(bytes);
   const fields=supplyRows(info);
   for(const [name,value] of fields){
    const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);
   }
   $('[data-status]').textContent=info.valid?'Power supply snapshot updated.':'Power supply data unavailable or stale.';
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;if(closing){if(!closed)dialog.close();else finish();}else $('[data-refresh]').disabled=false;}
 };
 $('[data-refresh]').onclick=load;document.body.append(dialog);dialog.showModal();await load();await done;
}
