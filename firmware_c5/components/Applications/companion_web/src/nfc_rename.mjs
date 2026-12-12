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

import {showNFCMutation} from './nfc_mutation.mjs';

export async function showNFCRename(link,file,options={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Rename NFC capture</h2><p data-name></p><label>New name<input data-stem maxlength="31" autocomplete="off"></label><p class="notice">The .nfc extension is kept. Matching Classic companion files and the saved card alias are renamed together.</p><p data-status role="status">No data has been changed.</p><div class="dialog-actions"><button data-delete>Rename capture</button><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-name]').textContent=file.path;
 const filename=file.path.split('/').at(-1);$('[data-stem]').value=filename.replace(/\.nfc$/i,'');
 return showNFCMutation(link,dialog,{
  op:0x14,request:()=>encodeRename(file.path,$('[data-stem]').value),
  controls:disabled=>{$('[data-stem]').disabled=disabled;},
  uncertain:'Request ended. Reopen the file browser to verify the capture name.',
  failure:'Rename not completed',recovery:'Reopen the file browser before retrying.',
  success:'Capture renamed.',stopping:'Waiting for storage cleanup…',working:'Renaming capture…',
 },options);
}

export function encodeRename(path,stem){
 const root='/sdcard/nfc/dumps/';
 if(typeof path!=='string'||!path.startsWith(root))throw Error('Choose a capture from the NFC library.');
 const filename=path.slice(root.length),encoder=new TextEncoder();
 if(!filename||/[\\/\r\n\0]/.test(filename)||filename.includes('..')||!/[.]nfc$/i.test(filename))throw Error('Invalid capture filename.');
 if(typeof stem!=='string'||!stem||/^[. ]|[ .]$|[\\/:*?"<>|\x00-\x1f]/.test(stem))throw Error('Choose a name without reserved filename characters.');
 const name=encoder.encode(filename),destination=encoder.encode(stem);
 if(name.length>127||destination.length>31)throw Error('The new name must fit in 31 UTF-8 bytes.');
 return Uint8Array.of(name.length,destination.length,...name,...destination);
}
