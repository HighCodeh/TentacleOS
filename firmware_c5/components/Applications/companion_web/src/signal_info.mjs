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

import {downloadRange} from './files.mjs';
const HEADER_BYTES=4096, MAX_FIELDS=32, MAX_VALUE=256, DESCRIPTION_BYTES=2048, DESCRIPTION_REPLY_BYTES=1024;
export function parseSignalHeader(bytes,{partial=false}={}){
 if(!(bytes instanceof Uint8Array)||bytes.length>HEADER_BYTES||bytes.includes(0))throw Error('Invalid Sub-GHz text header.');
 const text=new TextDecoder('utf-8',{fatal:true}).decode(bytes,{stream:partial});
 const lines=text.split('\n');if(partial)lines.pop();
 const rows=[];let raw=false;
 for(const line of lines){
  const colon=line.indexOf(':');if(colon<1||line.trimStart().startsWith('#'))continue;
  const name=line.slice(0,colon).trim(),value=line.slice(colon+1).trim();
  if(name==='RAW_Data'){raw=true;break;}
  if(name.length>48||value.length>MAX_VALUE||rows.length>=MAX_FIELDS)throw Error('Sub-GHz header exceeds preview limits.');
  rows.push([name,value]);
 }
 if(!rows.some(([name,value])=>name==='Filetype'&&(value==='High Boy SubGhz File'||/^Flipper SubGhz (Key|RAW) File$/.test(value))))throw Error('Unrecognized Sub-GHz file header.');
 return {rows,raw,partial};
}
export function formatSignalRows(rows){
 return rows.map(([name,value])=>{
  if(name==='Key'&&/^(?:[0-9a-f]{2}\s+)*[0-9a-f]{2}$/i.test(value)){
   const hex=value.replace(/\s/g,'').replace(/^0+(?=.)/,'').toUpperCase();
   return [name,'0x'+hex.padStart(8,'0')];
  }
  if(name==='Frequency'&&/^\d+$/.test(value)){
   const frequency=Number(value);
   if(Number.isSafeInteger(frequency)&&frequency>0)return [name,`${frequency/1000000} MHz`];
  }
  if(name==='Bit'||name==='Bits')return ['Bits',value];
  if(name==='Guard_time'&&/^\d+$/.test(value))return ['Guard time',`TE × ${value}`];
  if(name==='TE'&&/^\d+$/.test(value))return [name,value+' µs'];
  return [name,value];
 });
}
export async function showSignalInfo(link,file){
 if(!file||!Number.isSafeInteger(file.size)||file.size<=0)throw Error('Invalid signal file size.');
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Saved signal</h2><p data-path></p><dl data-fields class="details"></dl><details><summary>Original file fields</summary><dl data-original class="details"></dl></details><section><h3>Native protocol details</h3><pre data-description class="protocol-description">Load a complete decoded file to inspect protocol details.</pre><button data-describe disabled>Read protocol details</button></section><p data-status role="status">Reading signal header…</p><p class="hint">Read-only file information. The firmware validates the complete file when sending.</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-path]').textContent=file.name;
 let cancelled=false,pending=true,closed=false,finish,descriptionFields=null;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{cancelled=true;if(pending){$('[data-status]').textContent='Finishing the current file read…';$('[data-close]').disabled=true;}else dialog.close();};
 const disconnect=()=>{cancelled=true;dialog.close();};link.addEventListener?.('disconnected',disconnect);
 dialog.addEventListener('close',()=>{cancelled=true;closed=true;dialog.remove();link.removeEventListener?.('disconnected',disconnect);if(!pending)finish();},{once:true});
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});$('[data-close]').onclick=close;document.body.append(dialog);dialog.showModal();
 try{
  const size=Math.min(file.size,HEADER_BYTES),blob=await downloadRange(link,file.path,{offset:0,size},{isCancelled:()=>cancelled||!link.connected});
  const bytes=new Uint8Array(await blob.arrayBuffer());if(cancelled)return;
  const info=parseSignalHeader(bytes,{partial:file.size>size});
  if(!info.partial&&!info.raw&&!info.rows.some(([name,value])=>name==='Protocol'&&value==='RAW')&&bytes.length<=DESCRIPTION_BYTES){descriptionFields=bytes;$('[data-describe]').disabled=false;}
  for(const [selector,rows] of [['[data-fields]',formatSignalRows(info.rows)],['[data-original]',info.rows]])for(const [name,value] of rows){const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$(selector).append(row);}
  $('[data-status]').textContent=info.raw?'RAW timing data omitted from this preview.':info.partial?'Only complete fields from the first 4 KiB are shown.':'Signal header loaded.';
 }catch(error){if(!cancelled){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
 finally{pending=false;if(cancelled){if(!closed)dialog.close();else finish();}}
 $('[data-describe]').onclick=async()=>{
  if(cancelled||pending||!descriptionFields||!link.connected)return;
  pending=true;$('[data-describe]').disabled=true;$('[data-description]').textContent='Reading native protocol details…';
  try{
   const reply=await link.command(9,0x18,descriptionFields);
   if(cancelled)return;
   if(!(reply instanceof Uint8Array)||reply.length===0||reply.length>=DESCRIPTION_REPLY_BYTES||reply.includes(0))throw Error('Invalid protocol description.');
   $('[data-description]').textContent=new TextDecoder('utf-8',{fatal:true}).decode(reply);
  }catch(error){if(!cancelled)$('[data-description]').textContent='Protocol details unavailable: '+error.message;}
  finally{pending=false;if(cancelled){if(!closed)dialog.close();else finish();}else $('[data-describe]').disabled=false;}
 };
 await done;
}
