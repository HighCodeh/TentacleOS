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

const CATEGORY=0x12,START=0x48,STATUS=0x49,STOP=0x4a,PAGE=0x4b,ADD=0x4c;
const PAGE_KEYS=16,MAX_KEYS=384,delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
export function dictionaryKey(text){
 if(typeof text!=='string'||/[^0-9a-fA-F\s:-]/.test(text))throw Error('Enter exactly 12 hexadecimal digits.');
 const normalized=text.replace(/[\s:-]/g,'');
 if(!/^[0-9a-fA-F]{12}$/.test(normalized))throw Error('Enter exactly 12 hexadecimal digits.');
 return Uint8Array.from(normalized.match(/../g),pair=>parseInt(pair,16));
}
export function dictionaryStatus(bytes,ticket){
 if(!(bytes instanceof Uint8Array)||bytes.length!==12)throw Error('Invalid dictionary status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const count=view.getUint16(6,true);
 if(!ticket||view.getUint32(0,true)!==ticket||bytes[4]>1||bytes[5]>1||count>MAX_KEYS)throw Error('Dictionary session changed.');
 return {busy:!!bytes[4],duplicate:!!bytes[5],count,error:view.getInt32(8,true)};
}
export function dictionaryPage(bytes,ticket,first,total){
 if(!(bytes instanceof Uint8Array)||bytes.length<8)throw Error('Invalid dictionary page.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),count=view.getUint16(6,true);
 if(view.getUint32(0,true)!==ticket||view.getUint16(4,true)!==first||first>total||count!==Math.min(PAGE_KEYS,total-first)||bytes.length!==8+count*6)throw Error('Dictionary page changed. Refresh the dictionary.');
 return Array.from({length:count},(_,i)=>Array.from(bytes.subarray(8+i*6,14+i*6),value=>value.toString(16).padStart(2,'0').toUpperCase()).join(' '));
}
export class NfcDictionarySession{
 constructor(link){this.link=link;this.tail=Promise.resolve();this.ticket=0;this.attempted=false;this.closing=false;this.ready=false;this.count=0;this.retired=false;this.lost=()=>{this.retired=true;this.ready=false;};link.addEventListener?.('disconnected',this.lost);}
 dispose(){this.retired=true;this.ready=false;this.link.removeEventListener?.('disconnected',this.lost);}
 async command(op,payload){
  if(this.retired||this.link.connected===false)throw Error('Dictionary connection ended. Reopen after reconnecting.');
  const result=await this.link.command(CATEGORY,op,payload);
  if(this.retired||this.link.connected===false)throw Error('Dictionary connection ended. Reopen after reconnecting.');
  return result;
 }
 queue(work){const promise=this.tail.then(work);this.tail=promise.catch(()=>{});return promise;}
 payload(size=4){const bytes=new Uint8Array(size);new DataView(bytes.buffer).setUint32(0,this.ticket,true);return bytes;}
 start(){
  if(this.attempted||this.closing)return Promise.reject(Error('Dictionary already started.'));
  this.attempted=true;
  return this.queue(async()=>{const b=await this.command(START);if(b.length!==4)throw Error('Dictionary start was not confirmed. Close to recover.');this.ticket=new DataView(b.buffer,b.byteOffset,4).getUint32(0,true);if(!this.ticket)throw Error('Invalid dictionary ticket.');});
 }
 async status(){
  if(!this.ticket||this.closing)throw Error('Dictionary is closing or unavailable.');
  return this.queue(async()=>{this.ready=false;const result=dictionaryStatus(await this.command(STATUS,this.payload()),this.ticket);this.count=result.count;this.ready=!result.busy&&!result.error;return result;});
 }
 async waitReady({wait=delay}={}){
  for(let i=0;i<80;i++){const result=await this.status();if(!result.busy){if(result.error)throw Error('Dictionary error 0x'+(result.error>>>0).toString(16));return result;}await wait(200);}
  throw Error('Dictionary is still busy. Refresh before retrying.');
 }
 page(first){
  if(this.closing||!this.ready||!Number.isInteger(first)||first<0||first>this.count)return Promise.reject(Error('Dictionary page is unavailable.'));
  return this.queue(async()=>{const payload=this.payload(6);new DataView(payload.buffer).setUint16(4,first,true);return dictionaryPage(await this.command(PAGE,payload),this.ticket,first,this.count);});
 }
 add(text){
  if(this.closing||!this.ready)return Promise.reject(Error('Dictionary is not ready.'));
  let key;try{key=dictionaryKey(text);}catch(error){return Promise.reject(error);}
  this.ready=false;
  return this.queue(async()=>{const payload=this.payload(10);payload.set(key,4);key.fill(0);try{const reply=await this.command(ADD,payload);if(reply.length)throw Error('Unexpected key acknowledgement. Refresh status.');}finally{payload.fill(0);}});
 }
 async close({wait=delay}={}){
  this.closing=true;this.ready=false;await this.tail;
  if(!this.attempted||this.retired||!this.link.connected)return;
  if(!this.ticket){await this.link.close();return;}
  for(let i=0;i<40;i++){const reply=await this.queue(()=>this.command(STOP,this.payload()));if(reply.length!==1||reply[0]>1)throw Error('Invalid dictionary cleanup response. Retry Close.');if(!reply[0]){this.attempted=false;return;}await wait(200);}
  throw Error('Dictionary cleanup is pending. Retry Close.');
 }
}
export async function showNfcDictionary(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-protocol-dialog';
 dialog.innerHTML='<h2>Key dictionary</h2><p class="muted">MIFARE Classic · built-in and microSD keys</p><p data-count>Loading dictionary…</p><ul class="capture-list" data-keys></ul><div class="toolbar"><button data-prev disabled>Previous</button><span data-page></span><button data-next disabled>Next</button><button data-refresh disabled>Refresh</button></div><label>New key<input data-key type="password" autocomplete="off" spellcheck="false" maxlength="32" placeholder="12 hexadecimal digits"></label><button data-add disabled>Add key</button><p role="status" data-status>Reading the device dictionary…</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector),session=new NfcDictionarySession(link);
 let first=0,busy=false,closing=false,disposed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{const locked=busy||closing||session.closing||!link.connected;for(const selector of ['[data-key]','[data-add]'])$(selector).disabled=locked||!session.ready;$('[data-prev]').disabled=locked||!session.ready||first===0;$('[data-next]').disabled=locked||!session.ready||first+PAGE_KEYS>=session.count;$('[data-refresh]').disabled=locked||!session.ticket;$('[data-close]').disabled=closing;};
 const loadPage=async(target=first)=>{const keys=await session.page(target);if(closing||disposed)return;first=target;const list=$('[data-keys]');list.replaceChildren();for(let i=0;i<keys.length;i++){const row=document.createElement('li');row.className='node-entry';row.textContent=`#${first+i+1}  ${keys[i]}`;list.append(row);}$('[data-count]').textContent=`${session.count} keys loaded`;$('[data-page]').textContent=session.count?`${first+1}–${first+keys.length} / ${session.count}`:'Empty dictionary';};
 const perform=async action=>{if(busy||closing||disposed)return;busy=true;controls();try{await action();}catch(error){if(!closing&&!disposed)$('[data-status]').textContent=error.message;}finally{busy=false;if(!disposed)controls();}};
 const refresh=async()=>{const result=await session.waitReady();if(closing||disposed)return;if(first>=result.count)first=0;await loadPage();if(!closing&&!disposed)$('[data-status]').textContent='Device dictionary loaded.';};
 $('[data-prev]').onclick=()=>void perform(async()=>{await loadPage(Math.max(0,first-PAGE_KEYS));});
 $('[data-next]').onclick=()=>void perform(async()=>{await loadPage(first+PAGE_KEYS);});
 $('[data-refresh]').onclick=()=>void perform(refresh);
 $('[data-add]').onclick=()=>void perform(async()=>{const text=$('[data-key]').value;$('[data-key]').value='';await session.add(text);const result=await session.waitReady();if(closing||disposed)return;first=result.duplicate?first:Math.floor(Math.max(0,result.count-1)/PAGE_KEYS)*PAGE_KEYS;await loadPage();if(!closing&&!disposed)$('[data-status]').textContent=result.duplicate?'Key already exists in the dictionary.':'Key saved to the user dictionary on microSD.';});
 const close=async()=>{if(closing||disposed)return;closing=true;$('[data-key]').value='';controls();$('[data-status]').textContent='Closing dictionary…';try{await session.close();disposed=true;dialog.close();}catch(error){closing=false;$('[data-status]').textContent=error.message;controls();}};
 const lost=()=>{if(disposed)return;closing=true;$('[data-key]').value='';controls();$('[data-status]').textContent='Disconnected. Finishing pending request…';void session.tail.then(()=>{if(!disposed)dialog.close();});};
 link.addEventListener('disconnected',lost);
 $('[data-close]').onclick=()=>void close();dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});dialog.addEventListener('close',()=>{disposed=true;session.dispose();link.removeEventListener('disconnected',lost);$('[data-key]').value='';dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();void perform(async()=>{await session.start();if(!closing)await refresh();});await done;
}
