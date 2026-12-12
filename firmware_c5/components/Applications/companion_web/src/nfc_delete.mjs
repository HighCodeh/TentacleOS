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
export {parseMutationStatus as parseDeleteStatus} from './nfc_mutation.mjs';

export async function showNFCDelete(link,card,options={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Delete saved card?</h2><p data-name></p><p class="notice">Removes all saved aliases and readable dumps with this full UID and protocol family, including matching Classic binary/key companions. Unrelated cards and shared dictionaries are kept. The microSD must be mounted. This cannot be undone.</p><p data-status role="status">No data has been changed.</p><div class="dialog-actions"><button data-delete>Delete card and linked data</button><button data-close>Keep card</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-name]').textContent=(card.name||'Unnamed card')+' · '+card.uid;
 return showNFCMutation(link,dialog,{
  op:0x11,
  request:()=>{if(!(card.record instanceof Uint8Array)||card.record.length!==50)throw Error('Refresh the library before deleting this card.');return card.record.slice();},
  uncertain:'Request ended. Refresh the library to verify which data remains.',
  failure:'Deletion not completed',recovery:'Some files may already be removed; refresh the library before retrying.',
  success:'Card and linked data deleted.',stopping:'Waiting for storage cleanup. Already-deleted files cannot be restored.',working:'Deleting card and linked data…',
 },options);
}
