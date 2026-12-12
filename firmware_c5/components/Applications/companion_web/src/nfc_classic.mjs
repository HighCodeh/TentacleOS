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


const NFC=0x12,READ_BLOCK=4,WRITE_BLOCK=5,RECOVER=2,BLOCK_COUNT=64,BLOCK_BYTES=16;
export function encodeClassicRead(block,key){
 const compact=String(key).replace(/\s/g,'');
 if(!Number.isInteger(block)||block<0||block>=BLOCK_COUNT)throw Error('Choose a block from 0 to 63.');
 if(!/^[0-9a-fA-F]{12}$/.test(compact))throw Error('Key A must contain exactly six hexadecimal bytes.');
 return Uint8Array.from([block,...compact.match(/../g).map(value=>parseInt(value,16))]);
}
export function encodeClassicWrite(block,key,data){
 if(!Number.isInteger(block)||block<=0||block>=BLOCK_COUNT||block%4===3)throw Error('Choose an ordinary data block; manufacturer and sector trailers cannot be written.');
 const compact=String(data).replace(/\s/g,'');
 if(!/^[0-9a-fA-F]{32}$/.test(compact))throw Error('Enter exactly sixteen hexadecimal data bytes.');
 const header=encodeClassicRead(block,key),payload=new Uint8Array(header.length+BLOCK_BYTES);
 payload.set(header);header.fill(0);payload.set(compact.match(/../g).map(value=>parseInt(value,16)),header.length);return payload;
}
export function classicRows(data){
 if(!(data instanceof Uint8Array)||data.length!==BLOCK_BYTES)throw Error('Invalid Classic block response.');
 return Array.from({length:4},(_,row)=>{const bytes=data.slice(row*4,row*4+4);return {offset:row*4,hex:Array.from(bytes,value=>value.toString(16).padStart(2,'0').toUpperCase()).join(' '),ascii:Array.from(bytes,value=>value>=32&&value<=126?String.fromCharCode(value):'.').join('')};});
}
export class ClassicSession{
 constructor(link){this.link=link;this.tail=Promise.resolve();this.used=false;this.closing=false;}
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 read(block,key){if(this.closing)return Promise.reject(Error('Reader is closing.'));const payload=encodeClassicRead(block,key);this.used=true;return this.queue(async()=>{try{return classicRows(await this.link.command(NFC,READ_BLOCK,payload));}finally{payload.fill(0);}});}
 write(block,key,data){
  if(this.closing)return Promise.reject(Error('Reader is closing.'));
  const payload=encodeClassicWrite(block,key,data);this.used=true;
  return this.queue(async()=>{try{
   const response=await this.link.command(NFC,WRITE_BLOCK,payload);
   if(!(response instanceof Uint8Array)||response.length!==0)throw Error('Invalid write acknowledgement. Read the block before retrying.');
  }finally{payload.fill(0);}});
 }
 async recover(){await this.tail;if(this.used){await this.queue(()=>this.link.command(NFC,RECOVER));this.used=false;}}
 async close(){this.closing=true;await this.recover();}
}
export async function showClassicReader(link){
 const session=new ClassicSession(link),dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Classic 1K block inspector</h2><p class="muted">MIFARE Classic 1K · four-byte UID · Key A</p></div></div><p class="notice">Hold your card at the NFC antenna. Read a block to inspect its data. Writing requires confirmation and verifies the bytes on the presented card. Manufacturer and sector trailers are protected.</p><form data-form class="form"><label>Block<select data-block>'+Array.from({length:BLOCK_COUNT},(_,block)=>`<option value="${block}">Sector ${Math.floor(block/4)} · Block ${block}${block===0?' · Manufacturer':block%4===3?' · Sector trailer':''}</option>`).join('')+'</select></label><label>Key A<input data-key type="password" autocomplete="off" spellcheck="false" placeholder="Six hexadecimal bytes"></label><label class="check"><input data-show type="checkbox">Show key</label><button data-read class="primary" type="submit">Read block</button></form><h3 data-title>No block read</h3><table class="details"><thead><tr><th>Offset</th><th>Hexadecimal</th><th>ASCII</th></tr></thead><tbody data-bytes></tbody></table><section><h3>Edit ordinary data block</h3><label>Sixteen data bytes<textarea data-data spellcheck="false" autocomplete="off" placeholder="00 01 02 …"></textarea></label><label class="check"><input data-confirm type="checkbox">Write these bytes to the card currently at the antenna</label><button data-write disabled>Write and verify block</button></section><p data-status role="status">Ready. The radio starts only when you select Read block.</p><div class="dialog-actions"><button data-recover>Retry antenna cleanup</button><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s),status=$('[data-status]');let busy=false,closing=false,disposed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const refresh=()=>{const block=Number($('[data-block]').value);$('[data-write]').disabled=busy||closing||!link.connected||block<=0||block>=BLOCK_COUNT||block%4===3||!$('[data-confirm]').checked;$('[data-data]').disabled=busy||closing;$('[data-confirm]').disabled=busy||closing;$('[data-read]').disabled=busy||closing;$('[data-block]').disabled=busy||closing;$('[data-key]').disabled=busy||closing;$('[data-recover]').disabled=busy||closing;$('[data-close]').disabled=closing;};
 const fail=error=>{status.textContent=error.message+' Check the key/card and antenna cleanup status.';status.classList.add('error');};
 $('[data-show]').onchange=()=>{$('[data-key]').type=$('[data-show]').checked?'text':'password';};
 const resetConfirmation=()=>{$('[data-confirm]').checked=false;refresh();};
 $('[data-data]').oninput=resetConfirmation;$('[data-key]').oninput=resetConfirmation;$('[data-confirm]').onchange=refresh;
 $('[data-block]').onchange=()=>{resetConfirmation();$('[data-data]').value='';$('[data-title]').textContent='No block read';$('[data-bytes]').replaceChildren();};
 $('[data-form]').onsubmit=async event=>{event.preventDefault();if(busy||closing||disposed||!link.connected)return;const block=Number($('[data-block]').value);$('[data-confirm]').checked=false;$('[data-data]').value='';busy=true;refresh();$('[data-bytes]').replaceChildren();$('[data-title]').textContent='Reading block '+block;status.textContent='Authenticating and reading…';status.classList.remove('error');try{const rows=await session.read(block,$('[data-key]').value);if(disposed||closing)return;$('[data-data]').value=rows.map(row=>row.hex).join(' ');for(const row of rows){const tr=document.createElement('tr');for(const value of [row.offset.toString(16).padStart(2,'0'),row.hex,row.ascii]){const td=document.createElement('td');td.textContent=value;tr.append(td);}$('[data-bytes]').append(tr);}$('[data-title]').textContent='Sector '+Math.floor(block/4)+' · Block '+block;status.textContent='Read complete; antenna released.';}catch(error){if(!disposed&&!closing){$('[data-title]').textContent='Read failed';fail(error);}}finally{busy=false;if(!disposed)refresh();}};
 $('[data-write]').onclick=async()=>{
  if(busy||closing||disposed||!link.connected||!$('[data-confirm]').checked)return;
  const block=Number($('[data-block]').value),key=$('[data-key]').value,data=$('[data-data]').value;
  try{const checked=encodeClassicWrite(block,key,data);checked.fill(0);}catch(error){fail(error);return;}
  busy=true;$('[data-confirm]').checked=false;refresh();status.textContent='Writing and verifying block '+block+'…';status.classList.remove('error');
  try{await session.write(block,key,data);if(!disposed&&!closing){$('[data-bytes]').replaceChildren();$('[data-title]').textContent='Block '+block+' verified';status.textContent='Write verified; antenna released.';}}
  catch(error){if(!disposed&&!closing){$('[data-bytes]').replaceChildren();$('[data-title]').textContent='Write not confirmed';fail(error);}}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-recover]').onclick=async()=>{if(busy||closing||disposed)return;busy=true;refresh();try{await session.recover();if(!disposed&&!closing){status.textContent='Antenna cleanup completed.';status.classList.remove('error');}}catch(error){if(!disposed&&!closing)fail(error);}finally{busy=false;if(!disposed)refresh();}};
 const close=async()=>{if(closing||disposed)return;closing=true;refresh();status.textContent='Finishing NFC operation…';try{if(link.connected)await session.close();if(!disposed)dialog.close();}catch(error){if(!disposed)fail(error);}finally{closing=false;if(!disposed)refresh();}};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});const lost=()=>{
  closing=true;session.closing=true;$('[data-key]').value='';$('[data-data]').value='';$('[data-confirm]').checked=false;refresh();
  status.textContent='Disconnected. Finishing the pending NFC request…';
  void session.tail.then(()=>{if(!disposed)dialog.close();});
 };link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;$('[data-key]').value='';$('[data-data]').value='';link.removeEventListener('disconnected',lost);dialog.remove();session.closing=true;void session.tail.then(finish);},{once:true});document.body.append(dialog);dialog.showModal();refresh();await done;
}
