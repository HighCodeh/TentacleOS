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

const CATEGORY=0x12,START=0x40,STATUS=0x41,STOP=0x42,SUBMIT=0x43;
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
export function parseNfcConfig(bytes,ticket){
 if(!(bytes instanceof Uint8Array)||bytes.length!==32)throw Error('Invalid NFC configuration status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 if(!ticket||view.getUint32(0,true)!==ticket||bytes[4]!==1||bytes[5]>63||bytes[10]>1||bytes[11]>1||bytes[28]>1||bytes.slice(29).some(Boolean))throw Error('NFC configuration session changed.');
 const flags=bytes[5];
 return {running:!!(flags&1),ready:!!(flags&2),busy:!!(flags&4),stopping:!!(flags&8),field:!!(flags&16),diagnostic:!!(flags&32),identity:bytes[6],amplitude:bytes[7],regulator:view.getUint16(8,true),currentLimit:!!bytes[10],manual:!!bytes[11],error:view.getInt32(12,true),revision:view.getUint32(16,true),guard:view.getUint32(20,true),fdt:view.getUint32(24,true),validate:!!bytes[28]};
}
export class NfcConfigSession{
 constructor(link){this.link=link;this.tail=Promise.resolve();this.ticket=0;this.attempted=false;this.closing=false;}
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 payload(){const bytes=new Uint8Array(4);new DataView(bytes.buffer).setUint32(0,this.ticket,true);return bytes;}
 start(){
  if(this.attempted||this.closing)return Promise.reject(Error('NFC configuration already started.'));
  this.attempted=true;
  return this.queue(async()=>{const reply=await this.link.command(CATEGORY,START);if(reply.length!==4)throw Error('Invalid NFC start acknowledgement. Close to recover.');this.ticket=new DataView(reply.buffer,reply.byteOffset,4).getUint32(0,true);if(!this.ticket)throw Error('Invalid NFC configuration ticket.');});
 }
 status(){return this.queue(async()=>{if(!this.ticket)throw Error('NFC configuration unavailable.');return parseNfcConfig(await this.link.command(CATEGORY,STATUS,this.payload()),this.ticket);});}
 submit(operation){
  if(this.closing||!this.ticket||!Number.isInteger(operation)||operation<0||operation>6)return Promise.reject(Error('Invalid NFC configuration operation.'));
  return this.queue(async()=>{const payload=new Uint8Array(5);payload.set(this.payload());payload[4]=operation;const reply=await this.link.command(CATEGORY,SUBMIT,payload);if(reply.length)throw Error('Unexpected NFC acknowledgement; refresh status.');});
 }
 async close({wait=delay}={}){
  this.closing=true;await this.tail;
  if(!this.attempted||!this.link.connected)return;
  if(!this.ticket){await this.link.close();return;}
  const reply=await this.queue(()=>this.link.command(CATEGORY,STOP,this.payload()));
  if(reply.length)throw Error('Unexpected NFC stop acknowledgement. Retry Close.');
  for(let attempt=0;attempt<40;attempt++){
   const state=await this.status();if(!state.running){this.attempted=false;return;}await wait(200);
  }
  throw Error('NFC cleanup is still pending. Retry Close.');
 }
}
export async function showNfcConfig(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>NFC configuration</h2><p class="muted">13.56 MHz frontend · shared device settings</p><dl class="details"><div><dt>RF field</dt><dd data-field>Starting…</dd></div><div><dt>Poll timing</dt><dd data-timing>Reading…</dd></div></dl><div class="toolbar"><button data-field-on disabled>Enable field</button><button data-field-off disabled>Disable field</button></div><label>Poll rate<select data-poll disabled><option value="4">Slow · 5000 µs</option><option value="5">Normal · 1000 µs</option><option value="6">Fast · no guard delay</option><option value="custom" disabled>Custom timing</option></select></label><div class="toolbar"><button data-regulator disabled>Adjust regulator</button><button data-diagnostic disabled>Run diagnostic</button><button data-refresh disabled>Refresh</button></div><dl class="details" data-diagnostics hidden><div><dt>Chip identity</dt><dd data-id></dd></div><div><dt>Amplitude</dt><dd data-amplitude></dd></div><div><dt>Regulator</dt><dd data-voltage></dd></div><div><dt>Current limit</dt><dd data-limit></dd></div></dl><p role="status" data-status>Starting NFC…</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector),session=new NfcConfigSession(link);
 let busy=false,closing=false,disposed=false,timer=null,state=null,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{for(const selector of ['[data-field-on]','[data-field-off]','[data-poll]','[data-regulator]','[data-diagnostic]'])$(selector).disabled=busy||closing||session.closing||!link.connected||!state?.ready||state.busy||state.stopping;$('[data-refresh]').disabled=busy||closing||!session.ticket||!link.connected;$('[data-close]').disabled=closing;};
 const paint=result=>{
  state=result;$('[data-field]').textContent=state.field?'Enabled':'Disabled';
  $('[data-timing]').textContent=`${state.guard} µs guard · ${state.validate?state.fdt+' µs minimum FDT':'FDT validation off'}`;
  $('[data-poll]').value=state.validate||state.fdt?'custom':state.guard===5000?'4':state.guard===1000?'5':state.guard===0?'6':'custom';
  $('[data-diagnostics]').hidden=!state.diagnostic;
  if(state.diagnostic){$('[data-id]').textContent='0x'+state.identity.toString(16).padStart(2,'0');$('[data-amplitude]').textContent=String(state.amplitude);$('[data-voltage]').textContent=`${state.regulator} mV · ${state.manual?'manual':'automatic'}`;$('[data-limit]').textContent=state.currentLimit?'Active':'Clear';}
  $('[data-status]').textContent=state.error?'NFC error 0x'+(state.error>>>0).toString(16):state.stopping?'Stopping NFC…':state.busy?'Working…':state.ready?'Ready':'NFC stopped';
 };
 const clear=()=>{if(timer!==null)clearTimeout(timer);timer=null;};
 const perform=async action=>{
  if(busy||closing||disposed)return;busy=true;clear();controls();
  try{await action();if(closing||disposed)return;const result=await session.status();if(closing||disposed)return;paint(result);if(state.running)timer=setTimeout(()=>void perform(async()=>{}),700);}
  catch(error){if(!closing&&!disposed){state=null;$('[data-field]').textContent='Unknown';$('[data-status]').textContent=error.message;}}
  finally{busy=false;if(!disposed)controls();}
 };
 const close=async()=>{
  if(closing||disposed)return;closing=true;clear();controls();$('[data-status]').textContent='Stopping NFC…';
  try{await session.close();disposed=true;dialog.close();}
  catch(error){closing=false;$('[data-status]').textContent=error.message;controls();}
 };
 $('[data-field-on]').onclick=()=>void perform(()=>session.submit(1));
 $('[data-field-off]').onclick=()=>void perform(()=>session.submit(0));
 $('[data-poll]').onchange=()=>void perform(()=>session.submit(Number($('[data-poll]').value)));
 $('[data-regulator]').onclick=()=>void perform(()=>session.submit(2));
 $('[data-diagnostic]').onclick=()=>void perform(()=>session.submit(3));
 $('[data-refresh]').onclick=()=>void perform(async()=>{});
 $('[data-close]').onclick=()=>void close();
 dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 dialog.addEventListener('close',()=>{disposed=true;clear();dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();void perform(()=>session.start());await done;
}
