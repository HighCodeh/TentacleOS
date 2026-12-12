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

import {downloadFile} from './files.mjs';
import {showNFCArchiveCopy} from './nfc_archive_copy.mjs';
import {showNFCRename} from './nfc_rename.mjs';
import {showNFCArchiveDelete} from './nfc_archive_delete.mjs';

const MAX_ARCHIVE_BYTES=64*1024;
const FIELDS=['Filetype','Version','Device type','UID','ATQA','SAK'];
export function describeNFCArchive(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length>MAX_ARCHIVE_BYTES)throw Error('NFC preview is limited to 64 KiB.');
 if(bytes.includes(0))throw Error('This is a binary dump, not a text NFC archive.');
 const text=new TextDecoder('utf-8',{fatal:true}).decode(bytes),fields=new Map();
 for(const line of text.split(/\r?\n/)){
  if(line.trimStart().startsWith('#'))continue;
  const colon=line.indexOf(':');if(colon<0)continue;
  const name=line.slice(0,colon).trim(),value=line.slice(colon+1).trim();
  if(!FIELDS.includes(name))continue;
  if(fields.has(name))throw Error('Duplicate NFC identity field: '+name);
  if(!value||value.length>160)throw Error('Invalid NFC identity field: '+name);
  fields.set(name,value);
 }
 if(!['Flipper NFC device','Highboy NFC capture'].includes(fields.get('Filetype')))throw Error('Unsupported NFC archive header.');
 return {text,fields:FIELDS.filter(name=>fields.has(name)).map(name=>[name,fields.get(name)])};
}
export async function showNFCArchive(link,file){
 if(!file||!Number.isInteger(file.size)||file.size<0||file.size>MAX_ARCHIVE_BYTES)throw Error('NFC preview is limited to 64 KiB. Download larger dumps from Files.');
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Saved NFC capture</h2><p data-path class="muted"></p></div></div><dl data-fields class="details"></dl><p class="notice">Identification fields do not prove the dump is complete or suitable for emulation.</p><details><summary>Archive contents</summary><pre data-content class="console"></pre></details><p data-status role="status">Reading archive…</p><div class="dialog-actions"><button data-download disabled>Download original</button><button data-copy disabled>Save copy on Highboy</button><button data-rename disabled>Rename capture</button><button data-delete disabled>Delete capture</button><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-path]').textContent=file.path;
 let cancelled=false,loading=true,closed=false,finish,original=null,canCopy=false;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{cancelled=true;if(loading){$('[data-status]').textContent='Cancelling read…';$('[data-close]').disabled=true;}else dialog.close();};
 const disconnected=()=>{cancelled=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 $('[data-download]').onclick=()=>{
  if(loading||cancelled||!original)return;
  const url=URL.createObjectURL(original),anchor=document.createElement('a');
  try{
   anchor.href=url;anchor.download=file.path.split('/').at(-1);
   document.body.append(anchor);anchor.click();
   $('[data-status]').textContent='Original archive sent to browser downloads.';
  }finally{anchor.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);}
 };
 const mutate=async(action)=>{
  if(loading||cancelled||!original)return;
  loading=true;$('[data-copy]').disabled=true;$('[data-rename]').disabled=true;$('[data-download]').disabled=true;$('[data-delete]').disabled=true;
  try{const changed=await action(link,file);if(changed)cancelled=true;}
  finally{loading=false;if(cancelled){if(!closed)dialog.close();else finish();}else {$('[data-copy]').disabled=!canCopy;$('[data-rename]').disabled=false;$('[data-download]').disabled=!original;$('[data-delete]').disabled=false;}}
 };
 $('[data-copy]').onclick=()=>{if(canCopy)return mutate(showNFCArchiveCopy);};
 $('[data-rename]').onclick=()=>mutate(showNFCRename);
 $('[data-delete]').onclick=()=>mutate(showNFCArchiveDelete);
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;cancelled=true;original=null;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!loading)finish();},{once:true});
 document.body.append(dialog);dialog.showModal();
 try{
  const blob=await downloadFile(link,file.path,file.size,(received,total)=>{if(!cancelled)$('[data-status]').textContent=`Reading ${received} / ${total} bytes…`;},()=>cancelled||!link.connected);
  if(cancelled)return;
  const bytes=new Uint8Array(await blob.arrayBuffer());if(cancelled)return;
  original=blob;$('[data-download]').disabled=false;$('[data-delete]').disabled=false;$('[data-rename]').disabled=false;
  const archive=describeNFCArchive(bytes);canCopy=true;$('[data-copy]').disabled=false;
  for(const [name,value] of archive.fields){const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);}
  $('[data-content]').textContent=archive.text;$('[data-status]').textContent=`${file.size} bytes · File read complete`;
 }catch(error){if(!cancelled){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
 finally{loading=false;if(cancelled){if(!closed)dialog.close();else finish();}else{$('[data-close]').disabled=false;$('[data-close]').textContent='Close';}}
 await done;
}
