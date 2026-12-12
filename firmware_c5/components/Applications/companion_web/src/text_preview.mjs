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
const PREVIEW_BYTES=64*1024;
export async function previewTextFile(link,file) {
 if(!file||!Number.isInteger(file.size)||file.size<0)throw new Error('Invalid text file size.');
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Text preview</h2><p class="preview-path"></p><p class="preview-status" role="status"></p><pre class="console"></pre><div class="dialog-actions"><button>Cancel</button></div>';
 const path=dialog.querySelector('.preview-path'),status=dialog.querySelector('.preview-status'),text=dialog.querySelector('pre'),close=dialog.querySelector('button');
 path.textContent=file.path;
 let cancelled=false,loading=true,finish;
 const done=new Promise(resolve=>finish=resolve);
 const requestClose=()=>{cancelled=true;if(loading){status.textContent='Cancelling transfer…';close.disabled=true;}else dialog.close();};
 close.onclick=requestClose;dialog.addEventListener('cancel',event=>{event.preventDefault();requestClose();});
 dialog.addEventListener('close',()=>{cancelled=true;link.removeEventListener?.('disconnected',requestClose);dialog.remove();finish();},{once:true});
 link.addEventListener?.('disconnected',requestClose);
 document.body.append(dialog);dialog.showModal();
 try {
  const size=Math.min(file.size,PREVIEW_BYTES);
  const blob=await downloadFile(link,file.path,size,(received,total)=>{if(!cancelled)status.textContent=`Reading ${received} / ${total} bytes…`;},()=>cancelled||!link.connected);
  const bytes=new Uint8Array(await blob.arrayBuffer());
  if(!cancelled){
   if(bytes.includes(0))throw new Error('This file contains binary data and cannot be previewed as text.');
   try{text.textContent=new TextDecoder('utf-8',{fatal:true}).decode(bytes,{stream:file.size>size});}
   catch{throw new Error('This file is not UTF-8 text.');}
   status.textContent=file.size>size?`Showing the first ${size} of ${file.size} bytes. This is not the complete file.`:`${file.size} bytes · Read-only preview. The original file is unchanged.`;
  }
 } catch(error){if(!cancelled){status.textContent=error.message;status.classList.add('error');}}
 finally{loading=false;if(cancelled)dialog.close();else{close.disabled=false;close.textContent='Close';}}
 await done;
}
