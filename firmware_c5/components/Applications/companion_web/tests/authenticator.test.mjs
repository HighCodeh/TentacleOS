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



import test from 'node:test';
import assert from 'node:assert/strict';
import {AuthenticatorSession,parseAuthenticator,showAuthenticator,authOperations as ops} from '../src/authenticator.mjs';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function status({phase=2,flags=0,ticket=7,revision=0,operation=0,error=0,id=0,type=0,code='',presence=0}={}){
 const b=new Uint8Array(436),v=new DataView(b.buffer);b.set([1,phase,1,operation,flags]);
 v.setUint32(8,ticket,true);v.setUint32(12,revision,true);v.setInt32(16,error,true);v.setUint32(20,presence,true);v.setUint32(32,id,true);
 if(id){v.setUint32(36,30,true);b[40]=type;b[41]=6;b.set(new TextEncoder().encode('<account>'),42);}b.set(new TextEncoder().encode(code),172);return b;
}
function source(handler){const link=new EventTarget();link.connected=true;link.calls=[];link.command=async(cat,op,payload)=>{assert.equal(cat,0x16);link.calls.push([op,new Uint8Array(payload)]);return handler(op,payload);};return link;}
function device(options={}){let revision=0,operation=0;return source(async(op,payload)=>{if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});if(op===3){operation=payload[4];revision++;}return status({phase:operation===ops.erase?0:2,revision,operation,...options});});}
test('authenticator validates exact wire, UTF-8, secret-free metadata and sliced responses',()=>{
 const b=status({id:4,code:'123456'}),large=new Uint8Array(450);large.set(b,3);assert.equal(parseAuthenticator(large.subarray(3,439)).entry.label,'<account>');
 for(const change of [b=>b[0]=2,b=>b[1]=4,b=>b[2]=4,b=>b[3]=12,b=>b[4]=128,b=>b[6]=1,b=>b[41]=9,b=>b[42]=255,b=>b[435]=1,b=>b[8]=0]){const bytes=b.slice();change(bytes);assert.throws(()=>parseAuthenticator(bytes));}
 assert.throws(()=>parseAuthenticator(b.subarray(1)));assert.throws(()=>parseAuthenticator(status({flags:8,presence:1})));
});
test('vault opens explicitly, wipes copied password and closes with checked cleanup',async()=>{
 let borrowed;const link=source(async(op,payload)=>{if(op===1){borrowed=payload;assert.equal(new TextDecoder().decode(payload.subarray(1)),'password1');return Uint8Array.of(7,0,0,0);}return status({phase:op===4?0:2});});
 const session=new AuthenticatorSession(link,{wait:async()=>{}});assert.equal(link.calls.length,0);await session.open('password1');assert.ok(borrowed.every(v=>v===0));await session.close();assert.ok(session.closed);assert.equal(link.calls.filter(c=>c[0]===1).length,1);
});
test('invalid passwords and actions are rejected before transport',async()=>{
 const link=device(),session=new AuthenticatorSession(link);for(const password of ['short','a'.repeat(129),'password\0x'])await assert.rejects(session.open(password));assert.equal(link.calls.length,0);
 await session.open('password1');const count=link.calls.length;for(const [op,id,text] of [[12,0,''],[3,0,''],[4,1,''],[2,0,'wrong'],[2,0,'otpauth://'+ 'x'.repeat(1024)]])await assert.rejects(session.operate(op,id,text));assert.equal(link.calls.length,count);await session.close();
});
for(const error of [0x102,0x101,0x105])test('OTP import reports checked rejection without rewriting or replaying the URI: '+error,async()=>{
 const uri='otpauth://totp/batman%3Auser?secret=FEIJAO&issuer=batman&algorithm=SHA1&digits=6&period=30';
 let operation=0,revision=0,borrowed,polls=0;
 const link=source((op,payload)=>{
  if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});
  if(op===3){operation=payload[4];borrowed=payload;assert.equal(new TextDecoder().decode(payload.subarray(9)),uri);return status({operation,flags:1});}
  if(operation){polls++;revision=1;}return status({operation,revision,error:operation?error:0});
 });
 const session=new AuthenticatorSession(link,{wait:async()=>{}});await session.open('password1');
 await assert.rejects(session.operate(ops.add,0,uri),error===0x102?/Invalid otpauth URI.*Base32/:/operation failed/);
 assert.equal(polls,1);assert.equal(link.calls.filter(([op])=>op===3).length,1);assert.ok(borrowed.every(v=>v===0));
 assert.equal(session.state,null);await session.close();
});
test('HOTP increments once, waits for revision and never retries a failed mutation',async()=>{
 let operation=0,revision=0,poll=0,borrowed;const link=source(async(op,payload)=>{
  if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});
  if(op===3){operation=payload[4];borrowed=payload;return status({operation,flags:1,id:4,type:1});}
  if(operation&&++poll>1)revision=1;return status({operation,revision,flags:operation&&!revision?1:0,id:4,type:1,code:revision?'123456':''});
 });const session=new AuthenticatorSession(link,{wait:async()=>{}});await session.open('password1');const result=await session.operate(ops.hotp,4);assert.equal(result.code,'123456');assert.equal(link.calls.filter(c=>c[0]===3).length,1);assert.ok(borrowed.every(v=>v===0));await session.close();
});
test('USB Companion blocks FIDO re-enumeration while BLE/Web-compatible session starts once',async()=>{
 for(const conflict of [false,true]){const link=device({flags:conflict?32:0}),session=new AuthenticatorSession(link);await session.open('password1');if(conflict)await assert.rejects(session.operate(ops.start),/same USB/);else await session.operate(ops.start);assert.equal(link.calls.filter(c=>c[0]===3).length,conflict?0:1);await session.close();}
});
for(const kind of ['open','action','status'])test('authenticator disconnect retires pending '+kind+' even after reconnect',async()=>{
 let release,block=false;const base=device({id:4}),link=source((op,payload)=>block?new Promise(resolve=>release=resolve):base.command(0x16,op,payload));
 const session=new AuthenticatorSession(link);if(kind!=='open')await session.open('password1');block=true;
 const pending=kind==='open'?session.open('password1'):kind==='action'?session.operate(ops.code,4):session.read();await turn();
 link.dispatchEvent(new Event('disconnected'));link.connected=true;let finished=false;const closing=session.close().then(()=>finished=true);await turn();assert.equal(finished,false);
 release(kind==='open'?Uint8Array.of(7,0,0,0):status());await assert.rejects(pending,/ended/);await closing;const count=link.calls.length;await assert.rejects(session.open('password1'));assert.equal(link.calls.length,count);
});
test('Close during open drains the acknowledged ticket; failed cleanup is retryable',async()=>{
 let release,stops=0;const link=source(op=>op===1?new Promise(resolve=>release=resolve):op===4?(++stops===1?Promise.reject(Error('USB busy')):status({phase:0})):status());
 const session=new AuthenticatorSession(link,{wait:async()=>{}}),opening=session.open('password1');await turn();const closing=session.close();release(Uint8Array.of(7,0,0,0));await opening;await assert.rejects(closing,/USB busy/);assert.ok(!session.closed);await session.close();assert.equal(stops,2);assert.ok(session.closed);
});
test('lost opening reply can release uncertain ownership using empty CLOSE',async()=>{
 const link=source(op=>op===1?Promise.reject(Error('lost reply')):status({phase:0})),session=new AuthenticatorSession(link);await assert.rejects(session.open('password1'));await session.close();assert.equal(link.calls[1][0],4);assert.equal(link.calls[1][1].length,0);
});
test('closing before queued open starts sends no command',async()=>{
 const link=device(),session=new AuthenticatorSession(link);
 const opening=session.open('password1'),rejected=assert.rejects(opening,/closing/);
 await session.close();await rejected;assert.equal(link.calls.length,0);assert.ok(session.closed);
});
test('rejected vault password retires its ticket and allows a fresh explicit attempt',async()=>{
 let attempts=0;const link=source(op=>{if(op===1){attempts++;return Uint8Array.of(7,0,0,0);}return status({phase:attempts===1||op===4?0:2,error:attempts===1?0x103:0});});
 const session=new AuthenticatorSession(link);await assert.rejects(session.open('password1'),/could not be opened/);
 assert.equal(session.ticket,0);assert.equal(session.needsCleanup,false);
 await session.open('password2');assert.equal(attempts,2);await session.close();
});
class Element{
 constructor(){this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
 addEventListener(name,cb){this.listeners[name]=cb;}focus(){}showModal(){this.open=true;}close(){if(this.open){this.open=false;this.listeners.close?.();}}remove(){this.removed=true;}
}
test('invalid OTP guidance remains visible after refresh and Close stays usable',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 let operation=0,revision=0;
 const link=source((op,payload)=>{if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});
  if(op===3){operation=payload[4];revision++;}return status({operation,revision,error:operation?0x102:0});});
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');
  get('password').value='password1';await get('open').onclick();get('uri').value='otpauth://totp/test?secret=FEIJAO';
  await get('add').onclick();assert.match(get('status').textContent,/Invalid otpauth URI.*Base32/);
  await get('refresh').onclick();assert.match(get('status').textContent,/Invalid otpauth URI.*Base32/);
  assert.equal(link.calls.filter(([op])=>op===3).length,1);await get('close').onclick();await done;
 }finally{globalThis.document=previous;}
});
test('authentication dialog opens passively, clears password and renders account text literally',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};const link=device({id:4});
 try{const done=showAuthenticator(link),dialog=body.children[0];assert.equal(link.calls.length,0);dialog.querySelector('[data-password]').value='password1';const open=dialog.querySelector('[data-open]').onclick();assert.equal(dialog.querySelector('[data-password]').value,'');await open;assert.equal(dialog.querySelector('[data-label]').textContent,'<account>');await dialog.querySelector('[data-close]').onclick();await done;assert.ok(dialog.removed);}finally{globalThis.document=previous;}
});
for(const direction of ['previous','next'])test('account '+direction+' cancels deletion confirmation even when it selects the same ID',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};const link=device({id:4});
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');
  get('password').value='password1';await get('open').onclick();get('delete').onclick();
  await get(direction).onclick();get('delete').onclick();
  assert.equal(link.calls.filter(([op,payload])=>op===3&&payload[4]===ops.delete).length,0);
  await get('delete').onclick();assert.equal(link.calls.filter(([op,payload])=>op===3&&payload[4]===ops.delete).length,1);
  await get('close').onclick();await done;
 }finally{globalThis.document=previous;}
});
test('programmatic dialog close drains pending open before releasing its UI',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};let release;
 const link=source(op=>op===1?new Promise(resolve=>release=resolve):status({phase:op===4?0:2}));
 try{const done=showAuthenticator(link),dialog=body.children[0];dialog.querySelector('[data-password]').value='password1';
  const opening=dialog.querySelector('[data-open]').onclick();await turn();dialog.close();await turn();assert.ok(!dialog.removed);
  release(Uint8Array.of(7,0,0,0));await opening;await done;assert.ok(dialog.removed);assert.equal(link.calls.filter(([op])=>op===4).length,1);
 }finally{globalThis.document=previous;}
});
test('TOTP polling waits for synchronized time and a closed vault never reports ready',async t=>{
 t.mock.timers.enable({apis:['setTimeout']});
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 let synced=false,locked=false,operation=0,revision=0;
 const link=source(op=>{if(op===1)return Uint8Array.of(7,0,0,0);if(op===3){operation=ops.code;revision++;}return status({phase:locked||op===4?0:2,flags:synced?64:0,id:locked?0:4,operation,revision});});
 try{const done=showAuthenticator(link),dialog=body.children[0];dialog.querySelector('[data-password]').value='password1';await dialog.querySelector('[data-open]').onclick();
  t.mock.timers.tick(1000);await turn();assert.equal(link.calls.filter(([op])=>op===3).length,0);
  assert.match(dialog.querySelector('[data-code-state]').textContent,/requires a synchronized/);
  synced=true;t.mock.timers.tick(500);await turn();t.mock.timers.tick(500);await turn();
  assert.equal(link.calls.filter(([op])=>op===3).length,1);
  locked=true;await dialog.querySelector('[data-refresh]').onclick();assert.equal(dialog.querySelector('[data-status]').textContent,'Vault locked');
  await dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;}
});

for(const direction of ['previous','next'])for(const id of [0,4])test(direction+' wraps once and empty lists send one read, initial ID '+id,async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 let revision=0;const link=source((op,payload)=>{
  if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});
  if(op===3){revision++;assert.equal(payload[4],ops[direction]);const cursor=new DataView(payload.buffer,payload.byteOffset).getUint32(5,true);
   assert.equal(cursor,revision===1?id:0);return status({operation:ops[direction],revision,error:revision===1?0x105:0,id:revision===1?0:96});}
  return status({id});
 });
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');
  get('password').value='password1';await get('open').onclick();await get(direction).onclick();
  assert.equal(link.calls.filter(([op])=>op===3).length,id?2:1);
  await get('close').onclick();await done;
 }finally{globalThis.document=previous;}
});
for(const direction of ['previous','next'])for(const retirement of ['close','disconnect'])test(direction+' drains pending navigation without wrapping after '+retirement,async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};let release;
 const link=source(op=>op===1?Uint8Array.of(7,0,0,0):op===3?new Promise(resolve=>release=resolve):status({phase:op===4?0:2,id:4}));
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');
  get('password').value='password1';await get('open').onclick();const pending=get(direction).onclick();await turn();
  await get(direction).onclick();assert.equal(link.calls.filter(([op])=>op===3).length,1);
  if(retirement==='disconnect')link.dispatchEvent(new Event('disconnected'));else void get('close').onclick();
  await turn();assert.ok(!dialog.removed);release(status({operation:ops[direction],revision:1,error:0x105}));
  await pending;await done;assert.equal(link.calls.filter(([op])=>op===3).length,1);assert.ok(dialog.removed);
 }finally{globalThis.document=previous;}
});
test('USB has one checked toggle, live connection state and no duplicate pending start',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 let release,operation=0,revision=0,flags=0;const link=source((op,payload)=>{
  if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});
  if(op===3){operation=payload[4];revision++;if(operation===ops.start)return new Promise(resolve=>release=()=>{flags=2;resolve(status({operation,revision,flags}));});flags=0;}
  return status({operation,revision,flags});
 });
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');
  get('password').value='password1';await get('open').onclick();assert.equal(get('usb-state').textContent,'Stopped');
  const pending=get('toggle').onclick();await turn();await get('toggle').onclick();assert.equal(link.calls.filter(([op])=>op===3).length,1);
  release();await pending;assert.equal(get('usb-state').textContent,'Active');assert.equal(get('toggle').textContent,'Stop USB');
  flags=6;await get('refresh').onclick();assert.match(get('fido').textContent,/USB connected/);
  await get('toggle').onclick();assert.equal(operation,ops.stop);assert.equal(get('usb-state').textContent,'Stopped');
  await get('close').onclick();await done;
 }finally{globalThis.document=previous;}
});

test('failed USB stop stays uncertain until refresh and offers only cleanup retry',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 let error=0,revision=0,operation=0,flags=2;const link=source((op,payload)=>{
  if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});
  if(op===3){operation=payload[4];assert.equal(operation,ops.stop);revision++;error=revision===1?0x103:0;if(!error)flags=0;}
  return status({operation,revision,error,flags});
 });
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');
  get('password').value='password1';await get('open').onclick();await get('toggle').onclick();
  assert.equal(get('usb-state').textContent,'Status unavailable');assert.ok(get('toggle').disabled);
  await get('refresh').onclick();assert.equal(get('usb-state').textContent,'USB error');assert.equal(get('toggle').textContent,'Stop USB');
  await get('toggle').onclick();assert.equal(get('usb-state').textContent,'Stopped');assert.equal(revision,2);
  await get('close').onclick();await done;
 }finally{globalThis.document=previous;}
});

for(const operation of [ops.password,ops.backup,ops.erase])test('vault maintenance '+operation+' checks completion, copies text and never repeats a failed write',async()=>{
 let pending=false,revision=0,borrowed;
 const link=source((op,payload)=>{if(op===1)return Uint8Array.of(7,0,0,0);if(op===4)return status({phase:0});if(op===3){borrowed=payload;pending=true;return status({operation,flags:1});}if(pending)revision=1;return status({phase:operation===ops.erase&&pending?0:2,operation,revision});});
 const session=new AuthenticatorSession(link,{wait:async()=>{}});await session.open('password1');
 await session.operate(operation,0,operation===ops.password?'replacement password':operation===ops.backup?'fixture':'');
 assert.equal(link.calls.filter(([op])=>op===3).length,1);assert.ok(borrowed.every(v=>v===0));if(operation===ops.erase){assert.equal(session.ticket,0);assert.equal(session.needsCleanup,false);}await session.close();
});
test('vault maintenance rejects invalid password/name/identity before sending',async()=>{
 const link=device(),session=new AuthenticatorSession(link);await session.open('password1');const before=link.calls.length;
 for(const [op,id,text] of [[ops.password,0,'short'],[ops.password,0,'é'.repeat(65)],[ops.password,4,'password1'],[ops.backup,0,'../outside'],[ops.backup,0,'with space'],[ops.backup,0,'a'.repeat(49)],[ops.erase,0,'ERASE']])await assert.rejects(session.operate(op,id,text));
 assert.equal(link.calls.length,before);await session.close();
});
for(const operation of [ops.password,ops.backup,ops.erase])for(const exit of ['failure','close','disconnect'])test('vault maintenance '+operation+' '+exit+' does not replay',async()=>{
 let release,stops=0;const link=source(op=>op===1?Uint8Array.of(7,0,0,0):op===3?new Promise((resolve,reject)=>release={resolve,reject}):status({phase:op===4?(stops++,0):2}));
 const session=new AuthenticatorSession(link,{wait:async()=>{}});await session.open('password1');const action=session.operate(operation,0,operation===ops.password?'password2':operation===ops.backup?'fixture':'');await turn();
 let closing;if(exit!=='failure'){if(exit==='disconnect')link.dispatchEvent(new Event('disconnected'));closing=session.close();}
 if(exit==='failure')release.reject(Error('lost response'));else release.resolve(status({operation,revision:1}));
 if(exit==='close')await action;else await assert.rejects(action);if(closing)await closing;else await session.close();
 assert.equal(link.calls.filter(([op])=>op===3).length,1);assert.equal(stops,exit==='disconnect'?0:1);
});
test('encrypted backup download reads exactly one complete native snapshot',async()=>{
 const link=device(),session=new AuthenticatorSession(link);await session.open('password1');const original=link.command;let offset=0;
 link.command=async(cat,op,payload)=>{if(cat!==0)return original(cat,op,payload);assert.equal(op,0x42);const view=new DataView(payload.buffer,payload.byteOffset,payload.byteLength);assert.equal(view.getUint32(0,true),offset);const count=view.getUint16(4,true);offset+=count;assert.match(new TextDecoder().decode(payload.subarray(6)),/authentication.backups\/fixture.bin/);return new Uint8Array(count).fill(42);};
 const blob=await session.downloadBackup('fixture');assert.equal(blob.size,99536);assert.equal(offset,99536);await session.close();
});
test('backup download drains an in-flight chunk on disconnect without another read',async()=>{
 const link=device(),session=new AuthenticatorSession(link);await session.open('password1');let release,reads=0;link.command=()=>{reads++;return new Promise(resolve=>release=resolve);};
 const download=session.downloadBackup('fixture');await turn();link.dispatchEvent(new Event('disconnected'));let ended=false;const closing=session.close().then(()=>ended=true);await turn();assert.equal(ended,false);release(new Uint8Array(10));await assert.rejects(download);await closing;assert.equal(reads,1);
});
test('vault dialog requires matching password and typed erase confirmation',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};const link=device();
 try{const done=showAuthenticator(link),dialog=body.children[0],get=name=>dialog.querySelector('[data-'+name+']');get('password').value='password1';await get('open').onclick();
  get('new-password').value='password2';get('new-repeat').value='different';await get('change-password').onclick();assert.equal(link.calls.filter(([op])=>op===3).length,0);assert.equal(get('new-password').value,'');
  get('new-password').value=get('new-repeat').value='password2';await get('change-password').onclick();assert.equal(link.calls.at(-1)[1][4],ops.password);assert.equal(get('new-repeat').value,'');
  await get('erase').onclick();assert.equal(link.calls.filter(([op])=>op===3).length,1);get('erase-confirm').value='ERASE';await get('erase').onclick();assert.equal(link.calls.filter(([op])=>op===3).length,2);assert.equal(get('erase-confirm').value,'');
  await get('close').onclick();await done;
 }finally{globalThis.document=previous;}
});
test('console ownership is a valid wire value, unknown owners are rejected',()=>{const bytes=status();bytes[2]=2;assert.equal(parseAuthenticator(bytes).owner,2);bytes[2]=3;assert.throws(()=>parseAuthenticator(bytes));});

test('whole-vault deletion waits through READY and retained CLOSING until release',async()=>{
 let operation=0,reads=0;
 const link=source((op,payload)=>{if(op===1)return Uint8Array.of(7,0,0,0);if(op===3){operation=payload[4];return status({operation,revision:1});}if(operation)reads++;return status({operation,revision:operation?1:0,phase:operation?(reads<3?3:0):2,flags:operation&&reads<3?1:0});});
 const session=new AuthenticatorSession(link,{wait:async()=>{}});await session.open('password1');const state=await session.operate(ops.erase);assert.equal(state.phase,0);assert.equal(reads,3);assert.equal(link.calls.filter(([op])=>op===3).length,1);await session.close();
});
