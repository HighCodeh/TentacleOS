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

const CATEGORY=0x12,START=0x50,STATUS=0x51,STOP=0x52;
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const STATES=['Idle','Starting radio','Searching for peer','LLCP connected','Sending NDEF','Delivered','Transfer failed','Cancelled'];
export function p2pStatus(bytes,ticket){
 if(!(bytes instanceof Uint8Array)||bytes.length!==20)throw Error('Invalid P2P status.');
 const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 if(!ticket||v.getUint32(0,true)!==ticket||bytes[4]!==1||bytes[5]>1||bytes[6]>=STATES.length||bytes[7]>1||bytes[19])throw Error('P2P session changed.');
 return {running:!!bytes[5],state:bytes[6],label:STATES[bytes[6]],payload:bytes[7],error:v.getInt32(8,true),miu:v.getUint16(12,true),attempts:v.getUint16(14,true),length:v.getUint16(16,true),response:bytes[18]};
}
export class NfcP2pSession{
 constructor(link){this.link=link;this.tail=Promise.resolve();this.ticket=0;this.attempted=false;this.closing=false;this.retired=false;this.lost=()=>{this.retired=true;};link.addEventListener?.('disconnected',this.lost);}
 dispose(){this.retired=true;this.link.removeEventListener?.('disconnected',this.lost);}
 async command(op,payload){
  if(this.retired||this.link.connected===false)throw Error('P2P connection ended. Reopen after reconnecting.');
  const result=await this.link.command(CATEGORY,op,payload);
  if(this.retired||this.link.connected===false)throw Error('P2P connection ended. Reopen after reconnecting.');
  return result;
 }
 queue(work){const p=this.tail.then(work);this.tail=p.catch(()=>{});return p;}
 payload(){const b=new Uint8Array(4);new DataView(b.buffer).setUint32(0,this.ticket,true);return b;}
 start(kind){
  if(this.attempted||this.closing||!Number.isInteger(kind)||kind<0||kind>1)return Promise.reject(Error('Invalid P2P start.'));
  this.attempted=true;
  return this.queue(async()=>{const b=await this.command(START,Uint8Array.of(kind));if(b.length!==4)throw Error('P2P start was not confirmed. Close to recover.');this.ticket=new DataView(b.buffer,b.byteOffset,4).getUint32(0,true);if(!this.ticket)throw Error('Invalid P2P ticket.');});
 }
 status(){if(!this.ticket||this.closing)return Promise.reject(Error('P2P is unavailable.'));return this.queue(async()=>p2pStatus(await this.command(STATUS,this.payload()),this.ticket));}
 async close({wait=delay}={}){
  this.closing=true;await this.tail;
  if(!this.attempted||this.retired||!this.link.connected)return;
  if(!this.ticket){await this.link.close();return;}
  for(let i=0;i<40;i++){
   const b=await this.queue(()=>this.command(STOP,this.payload()));
   if(b.length!==1||b[0]>1)throw Error('Invalid P2P cleanup response. Retry Close.');
   if(!b[0]){this.attempted=false;return;}
   await wait(200);
  }
  throw Error('Radio cleanup is pending. Retry Close.');
 }
}
export async function showNfcP2p(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog transfer-dialog';
 dialog.innerHTML='<h2>Share via NFC</h2><p class="muted">NFC-DEP · LLCP · SNEP</p><label>Payload<select data-payload><option value="0">Text: High Boy NFC P2P</option><option value="1">URI: https://highboy.local/</option></select></label><p class="muted">Hold a compatible NFC-DEP peer near Highboy to send the selected message.</p><dl class="detail-grid"><dt>Link</dt><dd data-link>Not started</dd><dt>Search attempts</dt><dd data-attempts>—</dd><dt>NDEF size</dt><dd data-size>—</dd><dt>SNEP response</dt><dd data-response>—</dd></dl><p role="status" data-status>Choose a payload to begin.</p><div class="dialog-actions"><button data-start>Send</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 let session=null,busy=false,closing=false,disposed=false,timer,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{$('[data-start]').disabled=busy||closing||!!session||!link.connected;$('[data-payload]').disabled=busy||closing||!!session;$('[data-close]').disabled=closing;};
 const refresh=async()=>{
  if(!session||session.closing||busy||closing||disposed)return;
  busy=true;controls();
  try{const s=await session.status();if(closing||disposed)return;
   $('[data-link]').textContent=s.miu?`LLCP · MIU ${s.miu}`:s.label;
   $('[data-attempts]').textContent=String(s.attempts);$('[data-size]').textContent=`${s.length} bytes`;
   $('[data-response]').textContent=s.response?'0x'+s.response.toString(16).padStart(2,'0').toUpperCase():'—';
   $('[data-status]').textContent=s.label+(s.error?' · error 0x'+(s.error>>>0).toString(16):'');
   if(s.running)timer=setTimeout(()=>void refresh(),700);
   else {
    await session.close();
    if(!closing&&!disposed){session.dispose();session=null;$('[data-start]').textContent='Send again';}
   }
  }catch(error){if(!closing&&!disposed)$('[data-status]').textContent=error.message+' Close to release the radio.';}
  finally{busy=false;if(!disposed)controls();}
 };
 $('[data-start]').onclick=async()=>{
  if(busy||closing||disposed||session||!link.connected)return;
  session=new NfcP2pSession(link);busy=true;controls();$('[data-status]').textContent='Starting transfer…';
  try{await session.start(Number($('[data-payload]').value));busy=false;if(!closing&&!disposed)await refresh();}
  catch(error){if(!closing&&!disposed)$('[data-status]').textContent=error.message;}
  finally{busy=false;if(!disposed)controls();}
 };
 const close=async()=>{
  if(closing||disposed)return;closing=true;clearTimeout(timer);controls();$('[data-status]').textContent='Releasing NFC radio…';
  try{if(session)await session.close();disposed=true;dialog.close();}
  catch(error){closing=false;$('[data-status]').textContent=error.message;controls();}
 };
 $('[data-close]').onclick=()=>void close();dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 const lost=()=>{if(disposed)return;closing=true;clearTimeout(timer);session?.dispose();controls();$('[data-status]').textContent='Disconnected. Finishing pending request…';void (session?.tail??Promise.resolve()).then(()=>{if(!disposed)dialog.close();});};
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;clearTimeout(timer);session?.dispose();link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();controls();await done;
}
