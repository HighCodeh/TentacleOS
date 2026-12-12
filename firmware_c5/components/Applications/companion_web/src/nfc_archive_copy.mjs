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
import {encodeArchiveDelete} from './nfc_archive_delete.mjs';

export async function showNFCArchiveCopy(link,file,options={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Save an NFC copy</h2><p data-name></p><p class="notice">Highboy saves a new numbered .nfc archive on the microSD. The original and its saved-card links remain unchanged.</p><p data-status role="status">Ready to copy.</p><div class="dialog-actions"><button data-delete>Save copy on Highboy</button><button data-close>Cancel</button></div>';
 dialog.querySelector('[data-name]').textContent=file.path;
 return showNFCMutation(link,dialog,{
  op:0x16,request:()=>encodeArchiveDelete(file.path),controls:()=>{},
  uncertain:'Request ended. Refresh the NFC browser to check for the new copy.',
  failure:'Copy not saved',recovery:'Refresh the NFC browser before retrying.',
  success:'Numbered copy saved on Highboy. Refresh the NFC browser to open it.',
  stopping:'Waiting for storage cleanup…',working:'Saving NFC copy…',
 },options);
}
