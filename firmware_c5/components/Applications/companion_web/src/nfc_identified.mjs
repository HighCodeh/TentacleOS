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

import {parseTag} from './rf_tags.mjs';
import {showNFCMutation} from './nfc_mutation.mjs';

export function parseIdentifiedNFC(bytes){
 if(!(bytes instanceof Uint8Array))throw Error('Invalid NFC identification.');
 if(bytes.length===1&&bytes[0]===0)return null;
 if(bytes.length!==21)throw Error('Invalid NFC identification.');
 const rows=parseTag(0x12,bytes.subarray(0,17));
 const ticket=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getUint32(17,true);
 if(!rows||!ticket)throw Error('Invalid NFC capture ticket. Read the card again.');
 return {rows,ticket};
}
export function encodeIdentificationSave(ticket,name){
 if(!Number.isInteger(ticket)||ticket<1||ticket>0xffffffff)throw Error('Read the card again before saving.');
 const original=String(name??''),text=original.trim(),bytes=new TextEncoder().encode(text);
 if(!bytes.length||bytes.length>31||/[\x00-\x1f\x7f/\\]/.test(original))throw Error('Use a name of 1–31 UTF-8 bytes without slashes or control characters.');
 const data=new Uint8Array(5+bytes.length);new DataView(data.buffer).setUint32(0,ticket,true);data[4]=bytes.length;data.set(bytes,5);return data;
}
export async function showNFCIdentificationSave(link,capture,options={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-identification-dialog';
 dialog.innerHTML='<h2>Save NFC identification</h2><p data-identity></p><p class="notice">Saves the card identity in Highboy’s library. This is not a memory dump. An existing card with the same name is preserved; choose a different name for another card.</p><label>Name<input data-name maxlength="31" autocomplete="off" placeholder="My card"></label><p data-status role="status">Choose a name, then save.</p><div class="dialog-actions"><button data-delete class="primary">Save identification</button><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector);
 $('[data-identity]').textContent=capture.rows.filter(([name])=>['Protocol','UID','PUPI','IDm'].includes(name)).map(([,value])=>value).join(' · ');
 return showNFCMutation(link,dialog,{
  op:0x17,request:()=>encodeIdentificationSave(capture.ticket,$('[data-name]').value),
  controls:busy=>{$('[data-name]').disabled=busy;},
  uncertain:'Request ended. Check the card library before trying again.',
  failure:'Identification was not saved',recovery:'Check the library, use a different name if it already belongs to another card, or read the card again.',
  success:'Identification saved in Highboy’s card library.',
  stopping:'Waiting for storage cleanup. A completed save is kept.',working:'Saving identification…',
 },options);
}
