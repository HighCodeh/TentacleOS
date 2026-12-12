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

export function encodeArchiveDelete(path){
 const root='/sdcard/nfc/dumps/';
 if(typeof path!=='string'||!path.startsWith(root))throw Error('Choose a capture from the NFC library.');
 const name=path.slice(root.length),bytes=new TextEncoder().encode(name);
 if(!name||/[\\/\r\n\0]/.test(name)||name.includes('..')||!/[.]nfc$/i.test(name)||bytes.length>127)throw Error('Invalid NFC capture filename.');
 return Uint8Array.of(bytes.length,...bytes);
}
export async function showNFCArchiveDelete(link,file,options={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Delete NFC capture?</h2><p data-name></p><p class="notice">For a recognized card, this removes saved aliases and dumps with the same UID and protocol family, including Classic companion files. If the archive cannot identify a card, only this file is removed. This cannot be undone.</p><p data-status role="status">No data has been changed.</p><div class="dialog-actions"><button data-delete>Delete capture and linked data</button><button data-close>Keep capture</button></div>';
 dialog.querySelector('[data-name]').textContent=file.path;
 return showNFCMutation(link,dialog,{
  op:0x15,request:()=>encodeArchiveDelete(file.path),
  uncertain:'Request ended. Reopen the library to verify which files remain.',
  failure:'Deletion not completed',recovery:'Some files may already be removed. Refresh the library before retrying.',
  success:'Capture and linked data deleted.',stopping:'Waiting for storage cleanup. Deleted files cannot be restored.',working:'Deleting capture and linked data…',
 },options);
}
