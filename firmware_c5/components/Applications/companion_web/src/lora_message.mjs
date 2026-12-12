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


const MESSAGE_BYTES=159;
export function encodeDirectMessage(identity,text){
 if(!(identity instanceof Uint8Array)||![4,32].includes(identity.length))throw Error('Invalid LoRa recipient.');
 const bytes=new TextEncoder().encode(text);
 if(!bytes.length||bytes.length>MESSAGE_BYTES||bytes.includes(0))throw Error('Use 1–159 UTF-8 bytes without null characters.');
 const data=new Uint8Array(1+identity.length+bytes.length);data[0]=identity.length;data.set(identity,1);data.set(bytes,1+identity.length);return data;
}
export function parsePeerKey(data){
 if(data.length!==33||data[0]>1||(!data[0]&&data.subarray(1).some(byte=>byte!==0)))throw Error('Invalid peer-key status.');
 return {known:!!data[0],key:data.slice(1)};
}
export async function showLoRaMessage(link,node){
 if(!(node.identity instanceof Uint8Array)||![4,32].includes(node.identity.length))throw Error('Invalid LoRa recipient.');
 const identity=node.identity.slice(),dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Direct message</h2><p data-recipient class="muted"></p></div></div><dl class="details"><div><dt>Protocol</dt><dd data-protocol></dd></div><div><dt>Recipient identity</dt><dd data-identity class="wrap-value"></dd></div><div><dt>Stored public key</dt><dd data-key class="wrap-value">Reading…</dd></div></dl><button data-key-read type="button">Read key</button><p class="notice">A stored key is not independently verified identity. Encryption follows the native mesh settings at transmission time.</p><form data-form class="form"><label>Message<textarea data-text rows="5" placeholder="Write a message…" required></textarea></label><small data-count aria-live="polite">0 / 159 bytes</small><p data-status role="status">The active mesh must match this recipient.</p><p class="notice">Queued means accepted by Highboy, not delivered to the other radio. Closing this window does not recall an already submitted message.</p><div class="dialog-actions"><button data-send class="primary" type="submit" disabled>Queue message</button><button data-close type="button">Close</button></div></form>';
 const $=s=>dialog.querySelector(s),text=$('[data-text]'),send=$('[data-send]'),status=$('[data-status]');
 $('[data-recipient]').textContent=node.name||'LoRa node';$('[data-protocol]').textContent=identity.length===4?'Meshtastic':'MeshCore';$('[data-identity]').textContent=Array.from(identity,b=>b.toString(16).padStart(2,'0')).join('').toUpperCase();
 let busy=false,reading=false,keyReady=false,disposed=false,queued=false,closing=false,finish;const done=new Promise(resolve=>finish=resolve);
 const refresh=()=>{const bytes=new TextEncoder().encode(text.value||'');$('[data-count]').textContent=`${bytes.length} / ${MESSAGE_BYTES} bytes`;const invalid=!bytes.length||bytes.length>MESSAGE_BYTES||bytes.includes(0);$('[data-count]').classList.toggle('error',bytes.length>MESSAGE_BYTES||bytes.includes(0));send.disabled=closing||busy||reading||!keyReady||queued||!link.connected||invalid;text.disabled=closing||busy||queued;$('[data-key-read]').disabled=closing||busy||reading||queued;};
 const readKey=async()=>{if(disposed||closing||busy||reading||queued||!link.connected)return;reading=true;keyReady=false;refresh();$('[data-key]').textContent='Reading…';try{const value=parsePeerKey(await link.command(14,0x20,Uint8Array.from([identity.length,...identity])));if(disposed||closing)return;$('[data-key]').textContent=value.known?Array.from(value.key,b=>b.toString(16).padStart(2,'0')).join('').toUpperCase():'No public key stored for this node.';keyReady=true;status.textContent=value.known?'Stored key loaded. Identity verification is separate.':'No peer public key. Native mesh settings determine protection.';status.classList.remove('error');}catch(error){if(!disposed&&!closing){$('[data-key]').textContent='Unavailable';status.textContent=error.message;status.classList.add('error');}}finally{reading=false;if(closing)completeClose();else if(!disposed)refresh();}};
 $('[data-key-read]').onclick=readKey;
 text.oninput=refresh;
 $('[data-form]').onsubmit=async event=>{event.preventDefault();if(disposed||closing||busy||reading||!keyReady||queued||!link.connected)return;let payload;try{payload=encodeDirectMessage(identity,text.value);}catch(error){status.textContent=error.message;status.classList.add('error');return;}busy=true;refresh();status.textContent='Submitting to Highboy…';status.classList.remove('error');try{await link.command(14,0x16,payload);queued=true;if(!disposed&&!closing){status.textContent='Message queued. Check mesh activity for transmission status.';send.textContent='Queued';}}catch(error){if(!disposed&&!closing){status.textContent=error.message+' The reply was not confirmed; check mesh status before resending.';status.classList.add('error');}}finally{busy=false;if(closing)completeClose();else if(!disposed)refresh();}};
 const completeClose=()=>{if(busy||reading)return;if(disposed)finish(queued);else dialog.close();};
 const requestClose=()=>{closing=true;refresh();status.textContent='Finishing pending request…';$('[data-close]').disabled=true;completeClose();};
 $('[data-close]').onclick=requestClose;dialog.addEventListener('cancel',event=>{event.preventDefault();requestClose();});const disconnected=requestClose;link.addEventListener('disconnected',disconnected);
 dialog.addEventListener('close',()=>{disposed=true;closing=true;link.removeEventListener('disconnected',disconnected);dialog.remove();completeClose();},{once:true});document.body.append(dialog);dialog.showModal();refresh();text.focus();void readKey();return done;
}
