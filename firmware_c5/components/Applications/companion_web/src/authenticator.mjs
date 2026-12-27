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


import {downloadFile} from './files.mjs';

const BACKUP_SIZE=64+96*(12+1024)+16;
const BACKUP_ROOT='/sdcard/authentication.backups/';
function backupName(name){return typeof name==='string'&&/^[A-Za-z0-9_-]{1,48}$/.test(name);}
const CATEGORY=0x16,OPEN=1,STATUS=2,CONTROL=3,CLOSE=4;
const LOCKED=0,READY=2,STATUS_SIZE=436,MAX_POLLS=600,POLL_MS=100;
const PASSWORD_MIN=8,PASSWORD_MAX=128,URI_MAX=1024;
const INVALID_ARGUMENT=0x102;
const encoder=new TextEncoder(),decoder=new TextDecoder('utf-8',{fatal:true});
const pause=ms=>new Promise(resolve=>setTimeout(resolve,ms));
export const authOperations=Object.freeze({next:1,add:2,code:3,hotp:4,delete:5,start:6,stop:7,previous:8,password:9,backup:10,erase:11});
function operationError(state){return state.operation===authOperations.add&&state.error===INVALID_ARGUMENT?'Invalid otpauth URI. Check the Base32 secret and OTP parameters.':'Authenticator operation failed ('+state.error+').';}
function u32(number){const bytes=new Uint8Array(4);new DataView(bytes.buffer).setUint32(0,number,true);return bytes;}
function string(bytes){const end=bytes.indexOf(0);if(end<0||bytes.subarray(end).some(v=>v))throw Error('Malformed authenticator text.');const value=decoder.decode(bytes.subarray(0,end));if(/[\x00-\x1f\x7f]/.test(value))throw Error('Invalid authenticator text.');return value;}
export function parseAuthenticator(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==STATUS_SIZE||bytes[0]!==1||bytes[1]>3||bytes[2]>2||bytes[3]>authOperations.erase||bytes[4]&~127||bytes[5]||bytes[6]||bytes[7]||bytes[435])throw Error('Invalid authenticator status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const value={phase:bytes[1],owner:bytes[2],operation:bytes[3],busy:!!(bytes[4]&1),passkey:!!(bytes[4]&2),connected:!!(bytes[4]&4),presence:!!(bytes[4]&8),reset:!!(bytes[4]&16),usbConflict:!!(bytes[4]&32),timeSynchronized:!!(bytes[4]&64),
  ticket:view.getUint32(8,true),revision:view.getUint32(12,true),error:view.getInt32(16,true),presenceTicket:view.getUint32(20,true),remaining:view.getUint32(24,true),stackMinimum:view.getUint32(28,true),
  entry:{id:view.getUint32(32,true),period:view.getUint32(36,true),type:bytes[40],digits:bytes[41],label:string(bytes.subarray(42,107)),issuer:string(bytes.subarray(107,172))},
  code:string(bytes.subarray(172,181)),relyingParty:string(bytes.subarray(181,435))};
 if((value.phase!==LOCKED&&value.ticket===0)||(value.presence&&(value.presenceTicket===0||!value.passkey))||
  (value.entry.id&&(value.entry.id>96||value.entry.type>1||value.entry.digits<6||value.entry.digits>8||value.entry.period<15||value.entry.period>120||!value.entry.label))||
  (value.code!==''&&(!/^\d{6,8}$/.test(value.code)||value.code.length!==value.entry.digits))||value.remaining>120)throw Error('Invalid authenticator fields.');
 return value;
}
export class AuthenticatorSession{
 constructor(link,{wait=pause}={}){
  this.link=link;this.wait=wait;this.ticket=0;this.state=null;this.pending=null;this.retired=false;this.closed=false;this.closing=false;this.needsCleanup=false;
  this.disconnected=()=>{this.retired=true;this.state=null;};link.addEventListener?.('disconnected',this.disconnected);
 }
 current(){return !this.retired&&!this.closed&&this.link.connected!==false;}
 async command(op,payload){if(!this.current())throw Error('Authenticator connection ended.');const bytes=await this.link.command(CATEGORY,op,payload);if(!this.current())throw Error('Authenticator connection ended.');return bytes;}
 async run(work){if(this.pending||this.closing)throw Error('An authenticator operation is pending.');if(!this.current())throw Error('Authenticator connection ended.');const task=Promise.resolve().then(()=>{if(this.closing)throw Error("Authenticator is closing.");return work();});this.pending=task;try{return await task;}catch(error){this.state=null;throw error;}finally{if(this.pending===task)this.pending=null;}}
 accept(bytes){const state=parseAuthenticator(bytes);if(this.ticket&&state.ticket!==this.ticket)throw Error('Authenticator ticket changed.');this.state=state;return state;}
 async readStatus(){return this.accept(await this.command(STATUS,u32(this.ticket)));}
 read(){return this.run(()=>this.readStatus());}
 open(password,create=false){return this.run(async()=>{
  if(this.needsCleanup)throw Error('Lock the previous vault session before opening another.');
  if(typeof password!=='string'||password.includes('\0')||typeof create!=='boolean')throw Error('Invalid vault password.');
  const secret=encoder.encode(password);if(secret.length<PASSWORD_MIN||secret.length>PASSWORD_MAX){secret.fill(0);throw Error('Use 8–128 UTF-8 bytes for the vault password.');}
  const payload=new Uint8Array(secret.length+1);payload[0]=+create;payload.set(secret,1);secret.fill(0);this.needsCleanup=true;
  try{const reply=await this.command(OPEN,payload);if(reply.length!==4)throw Error('Uncertain vault opening. Lock to release it.');this.ticket=new DataView(reply.buffer,reply.byteOffset,reply.byteLength).getUint32(0,true);if(!this.ticket)throw Error('Invalid vault ticket.');}finally{payload.fill(0);}
  for(let poll=0;poll<MAX_POLLS;poll++){
   if(this.closing)return null;
   const state=await this.readStatus();if(state.phase===READY&&!state.busy)return state;
   if(state.phase===LOCKED){this.needsCleanup=false;this.ticket=0;throw Error('Vault could not be opened ('+state.error+'). Check the password and microSD.');}
   await this.wait(POLL_MS);
  }
  throw Error('Vault opening is still pending. Lock to cancel safely.');
 });}
 operate(operation,id=0,text=''){return this.run(async()=>{
  const before=this.state;
  if(!before||before.phase!==READY||before.busy||!this.ticket)throw Error('Refresh the vault state before another action.');
  if(!Object.values(authOperations).includes(operation)||!Number.isInteger(id)||id<0||id>96||typeof text!=='string'||text.includes('\0'))throw Error('Invalid authenticator action.');
  if(before.passkey&&operation!==authOperations.stop)throw Error('Stop the USB authenticator before editing accounts.');
  if(operation===authOperations.start&&before.usbConflict)throw Error('This Companion uses the same USB port. Start passkeys from Highboy, BLE or the WebUI.');
  if([3,4,5].includes(operation)&&id===0)throw Error('Select an account first.');
  if(operation===4&&before.entry.type!==1)throw Error('This is not a HOTP account.');
  const encoded=encoder.encode(text);if(encoded.length>URI_MAX||(![2,9,10].includes(operation)&&encoded.length)||operation===2&&!text.startsWith('otpauth://')){encoded.fill(0);throw Error('Enter a bounded otpauth URI.');}
  if((operation===9&&(encoded.length<PASSWORD_MIN||encoded.length>PASSWORD_MAX))||(operation===10&&!backupName(text))||(operation>=9&&id!==0)){encoded.fill(0);throw Error('Invalid vault password or backup name.');}
  const payload=new Uint8Array(9+encoded.length);payload.set(u32(this.ticket));payload[4]=operation;payload.set(u32(id),5);payload.set(encoded,9);encoded.fill(0);
  let state;this.state=null;
  try{state=this.accept(await this.command(CONTROL,payload));}finally{payload.fill(0);}
  for(let poll=0;poll<MAX_POLLS;poll++){
   if(this.closing)return null;
   if(operation===authOperations.erase&&state.phase===LOCKED&&!state.busy&&state.operation===operation&&state.revision!==before.revision&&state.error===0){this.needsCleanup=false;this.ticket=0;return state;}
   if(operation===authOperations.erase&&state.phase===3){await this.wait(POLL_MS);state=await this.readStatus();continue;}
   if(state.phase!==READY)throw Error('Vault is no longer ready. Lock to finish cleanup.');
   if(!state.busy){
    if(state.operation!==operation||state.revision===before.revision)throw Error('Authenticator operation was not confirmed. Refresh before retrying.');
    if(state.error!==0&&!([authOperations.next,authOperations.previous].includes(operation)&&state.error===0x105))throw Error(operationError(state));
    if(operation===authOperations.erase){await this.wait(POLL_MS);state=await this.readStatus();continue;}
    return state;
   }
   await this.wait(POLL_MS);state=await this.readStatus();
  }
  throw Error('Authenticator action is still pending. Refresh its state.');
 });}
 downloadBackup(name){return this.run(async()=>{
  if(!backupName(name))throw Error('Invalid backup name.');
  return downloadFile({command:(...args)=>{if(!this.current()||this.closing)throw Error('Backup download cancelled.');return this.link.command(...args);}},BACKUP_ROOT+name+'.bin',BACKUP_SIZE,undefined,()=>this.closing||!this.current());
 });}
 async close(){
  if(this.closed)return;
  if(this.cleanup)return this.cleanup;
  this.closing=true;
  this.cleanup=(async()=>{
   try{await this.pending;}catch{}
   if(!this.current()){this.dispose();return;}
   if(this.needsCleanup){
    let state=this.accept(await this.command(CLOSE,this.ticket?u32(this.ticket):new Uint8Array()));
    if(!this.ticket)this.ticket=state.ticket;
    for(let poll=0;state.phase!==LOCKED&&poll<MAX_POLLS;poll++){await this.wait(POLL_MS);state=await this.readStatus();}
    if(state.phase!==LOCKED)throw Error('Vault cleanup is pending. Retry Close.');
   }
   this.dispose();
  })();
  try{await this.cleanup;}finally{this.cleanup=null;}
 }
 dispose(){this.closed=true;this.state=null;this.link.removeEventListener?.('disconnected',this.disconnected);}
}

export async function showAuthenticator(link,options={}){
 const session=new AuthenticatorSession(link,options),dialog=document.createElement('dialog');dialog.className='editor-dialog auth-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Authentication</h2><p>TOTP · HOTP · FIDO2 passkeys</p></div></div><section data-unlock class="form"><p>Your encrypted vault stays on the microSD across firmware updates. Keep its password and a backup of the card.</p><label>Vault password<input data-password type="password" maxlength="128" autocomplete="off"></label><label class="check"><input data-create type="checkbox"> Create a new vault (never overwrites an existing vault)</label><label data-repeat-label hidden>Repeat password<input data-repeat type="password" maxlength="128" autocomplete="off"></label><button data-open class="primary">Unlock vault</button></section><section data-accounts hidden><div class="auth-code-card"><small data-issuer></small><h3 data-label>Choose an account</h3><output data-code class="clock-value">—</output><progress data-period max="30" value="0"></progress><small data-code-state></small></div><div class="toolbar"><button data-previous>Previous account</button><button data-next>Next account</button><button data-hotp disabled>Generate HOTP</button><button data-delete disabled>Delete selected…</button></div><label>Account setup URI<input data-uri type="password" maxlength="1024" autocomplete="off" placeholder="otpauth://totp/…"></label><button data-add>Add account</button></section><section data-passkeys hidden><div class="auth-usb-card"><small>FIDO2 / WebAuthn</small><h3 data-usb-state>Stopped</h3><p data-fido>Start explicitly, then connect Highboy to the computer.</p><button data-toggle class="primary">Start USB</button></div><p class="notice">The computer manages the FIDO2 PIN. Each presence request requires the physical OK button on Highboy.</p></section><section data-vault hidden class="form"><h3>Manage vault</h3><label>New vault password<input data-new-password type="password" maxlength="128" autocomplete="off"></label><label>Repeat new password<input data-new-repeat type="password" maxlength="128" autocomplete="off"></label><button data-change-password>Change password</button><label>Backup name (letters, digits, - or _)<input data-backup-name maxlength="48" value="highboy-backup"></label><button data-backup>Export and download encrypted backup</button><p>On a new card, copy the backup as authentication/vault0.bin and unlock with its original password. Older backups restore older HOTP and passkey counters; services may require recovery.</p><label>Type ERASE to delete all accounts and passkeys<input data-erase-confirm autocomplete="off"></label><button data-erase>Delete entire vault</button></section><p data-status role="status">Vault locked</p><div class="dialog-actions"><button data-refresh disabled>Refresh</button><button data-time>Date & time settings</button><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s);let busy=false,closing=false,disposed=false,timer,finish,intent,lastCodeAt=0,deleteId=0;
 const done=new Promise(resolve=>finish=resolve);
 function clearInputs(){for(const field of ['password','repeat','uri','new-password','new-repeat','erase-confirm'])$('[data-'+field+']').value='';}
 function cancelDelete(){deleteId=0;$('[data-delete]').textContent='Delete selected…';}
 function usbError(state){return !!state?.error&&[authOperations.start,authOperations.stop].includes(state.operation);}
 function usbCleanup(state){return state?.passkey||usbError(state);}
 function controls(){
  const state=session.state,ready=state?.phase===READY&&!state.busy&&!busy&&!closing;
  for(const field of ['open','password','repeat','create'])$('[data-'+field+']').disabled=busy||closing||session.needsCleanup;
  for(const field of ['previous','next','add','uri'])$('[data-'+field+']').disabled=!ready||state.passkey;
  for(const field of ['new-password','new-repeat','change-password','backup-name','backup','erase-confirm','erase'])$('[data-'+field+']').disabled=!ready||state.passkey;
  $('[data-hotp]').disabled=!ready||state.passkey||!state.entry.id||state.entry.type!==1;
  $('[data-delete]').disabled=!ready||state.passkey||!state.entry.id;
  $('[data-toggle]').disabled=!ready||(!state.passkey&&state.usbConflict);
  $('[data-toggle]').textContent=busy||state?.busy?'Please wait…':usbCleanup(state)?'Stop USB':'Start USB';
  $('[data-refresh]').disabled=busy||closing||!session.ticket;
  $('[data-time]').disabled=busy||closing;
 }
 function paint(state){
  if(!state)return;
  if(deleteId&&deleteId!==state.entry.id)cancelDelete();
  $('[data-unlock]').hidden=state.phase!==LOCKED;
  $('[data-vault]').hidden=state.phase!==READY;
  $('[data-accounts]').hidden=state.phase!==READY;
  $('[data-passkeys]').hidden=state.phase!==READY;
  $('[data-label]').textContent=state.entry.label||'No account selected';$('[data-issuer]').textContent=state.entry.issuer;
  $('[data-code]').textContent=state.code||'—';$('[data-period]').max=state.entry.period||30;$('[data-period]').value=state.remaining;
  $('[data-code-state]').textContent=state.entry.id?(state.entry.type===1?'Generate advances and saves the HOTP counter.':!state.timeSynchronized?'TOTP requires a synchronized UTC clock.':state.code?'Expires in '+state.remaining+' seconds':'Clock synchronized · waiting for the next code.'):'Add an account using its setup URI.';
  $('[data-usb-state]').textContent=state.busy?'Updating USB…':usbError(state)?'USB error':state.passkey?'Active':'Stopped';
  $('[data-usb-state]').className=state.busy?'auth-usb-pending':!usbError(state)&&state.passkey?'auth-usb-active':'auth-usb-stopped';
  $("[data-fido]").textContent=usbError(state)?'USB action failed. Stop to release the connection.':state.presence?(state.reset?'Reset requested: confirm on Highboy.':'Confirm on Highboy: '+(state.relyingParty||'USB passkey request')):state.usbConflict?'Companion is using USB. Start passkeys from Highboy, BLE or the WebUI.':state.passkey?(state.connected?'USB connected · waiting for a request':'USB authenticator active · connect a computer'):'Stopped · ES256 / P-256 passkeys';
 }
 async function perform(work,message=''){
  if(busy||closing)return;busy=true;clearTimeout(timer);controls();
  try{const state=await work();if(!closing){paint(state);const failed=state?.error&&!(state.error===0x105&&[authOperations.next,authOperations.previous].includes(state.operation));$('[data-status]').textContent=failed?operationError(state):message||(['Vault locked','Opening vault…','Vault ready','Locking vault…'][state?.phase]||'Waiting for vault status');if(failed)$('[data-status]').classList.add('error');else $('[data-status]').classList.remove('error');}}
  catch(error){cancelDelete();if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');$("[data-code]").textContent='—';$('[data-usb-state]').textContent='Status unavailable';$('[data-usb-state]').className='auth-usb-pending';$('[data-fido]').textContent='Refresh to confirm the USB state before another action.';}}
  finally{busy=false;controls();if(!closing&&session.ticket&&session.state?.phase!==LOCKED)timer=setTimeout(poll,500);}
 }
 async function poll(){
  const state=session.state;
  if(state?.phase===READY&&!state.busy&&!state.passkey&&state.timeSynchronized&&state.entry.id&&state.entry.type===0&&Date.now()-lastCodeAt>=1000){lastCodeAt=Date.now();await perform(()=>session.operate(authOperations.code,state.entry.id));}
  else await perform(()=>session.read());
 }
 async function close(){
  if(disposed)return;closing=true;clearTimeout(timer);clearInputs();controls();$('[data-close]').disabled=true;
  try{await session.close();disposed=true;dialog.close();clearTimeout(timer);clearInputs();link.removeEventListener?.("disconnected",disconnected);dialog.remove();finish(intent);}
  catch(error){$('[data-status]').textContent=error.message;$('[data-close]').textContent='Retry Close';}
  finally{$('[data-close]').disabled=false;}
 }
 const disconnected=()=>{intent=undefined;void close();};link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 dialog.addEventListener('close',()=>{if(!disposed){void close();return;}clearTimeout(timer);clearInputs();link.removeEventListener?.('disconnected',disconnected);dialog.remove();finish(intent);});
 $('[data-create]').onchange=()=>{if(!busy&&!closing){const create=$('[data-create]').checked;$('[data-repeat-label]').hidden=!create;$('[data-open]').textContent=create?'Create vault':'Unlock vault';}};
 $('[data-open]').onclick=()=>{const password=$('[data-password]').value,create=$('[data-create]').checked;if(create&&password!==$('[data-repeat]').value){$('[data-status]').textContent='Passwords do not match.';clearInputs();return;}clearInputs();return perform(()=>session.open(password,create));};
 for(const direction of ['previous','next'])$('[data-'+direction+']').onclick=()=>{cancelDelete();return perform(async()=>{
  const id=session.state.entry.id;let state=await session.operate(authOperations[direction],id);
  if(state?.error===0x105&&id!==0&&!closing)state=await session.operate(authOperations[direction]);
  return state;
 });};
 $('[data-add]').onclick=()=>{cancelDelete();const uri=$('[data-uri]').value;$('[data-uri]').value='';return perform(()=>session.operate(authOperations.add,0,uri),'Account saved.');};
 $('[data-hotp]').onclick=()=>perform(()=>session.operate(authOperations.hotp,session.state.entry.id));
 $('[data-delete]').onclick=()=>{if(busy||closing||!session.state?.entry.id)return;const id=session.state.entry.id;if(deleteId!==id){deleteId=id;$('[data-delete]').textContent='Confirm delete selected';return;}deleteId=0;$('[data-delete]').textContent='Delete selected…';return perform(()=>session.operate(authOperations.delete,id),'Account deleted.');};
 $("[data-toggle]").onclick=()=>perform(()=>session.operate(usbCleanup(session.state)?authOperations.stop:authOperations.start));
 $('[data-change-password]').onclick=()=>{const password=$('[data-new-password]').value,repeat=$('[data-new-repeat]').value;$('[data-new-password]').value='';$('[data-new-repeat]').value='';if(password!==repeat){$('[data-status]').textContent='Passwords do not match.';return;}return perform(()=>session.operate(authOperations.password,0,password),'Password changed. Existing backups keep their original password.');};
 $('[data-backup]').onclick=()=>{const name=$('[data-backup-name]').value;return perform(async()=>{const state=await session.operate(authOperations.backup,0,name);if(closing||!session.current())return state;const blob=await session.downloadBackup(name);if(!closing&&session.current()){const url=URL.createObjectURL(blob),anchor=document.createElement('a');try{anchor.href=url;anchor.download=name+'.bin';document.body.append(anchor);anchor.click();}finally{anchor.remove();URL.revokeObjectURL(url);}}return state;},'Encrypted backup saved on microSD; browser download requested. Check the downloaded file.');};
 $('[data-erase]').onclick=()=>{if($('[data-erase-confirm]').value!=='ERASE'){$('[data-status]').textContent='Type ERASE to confirm deletion of the entire vault.';return;}$('[data-erase-confirm]').value='';return perform(()=>session.operate(authOperations.erase),'Vault deleted. Exported backups remain unchanged.');};
 $('[data-refresh]').onclick=()=>perform(()=>session.read());$('[data-close]').onclick=close;
 $('[data-time]').onclick=()=>{if(!busy&&!closing){intent='time';void close();}};
 document.body.append(dialog);dialog.showModal();controls();$('[data-password]').focus();return done;
}
