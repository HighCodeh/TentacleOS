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
import {encodeClassicRead,encodeClassicWrite,classicRows,ClassicSession,showClassicReader} from '../src/nfc_classic.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 focus(){this.focused=true;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}

const turn=()=>new Promise(resolve=>setImmediate(resolve));
test('Classic read validates geometry and Key A; displays all sixteen bytes safely',()=>{
 assert.deepEqual([...encodeClassicRead(63,'FF ff 01 02 03 04')],[63,255,255,1,2,3,4]);
 for(const block of [-1,64,1.5])assert.throws(()=>encodeClassicRead(block,'FFFFFFFFFFFF'));
 for(const key of ['', 'FFFFFFFFFF', 'GGFFFFFFFFFF'])assert.throws(()=>encodeClassicRead(0,key));
 const rows=classicRows(Uint8Array.from({length:16},(_,i)=>i+60));
 assert.equal(rows.length,4);assert.equal(rows[0].ascii,'<=>?');assert.equal(rows[3].offset,12);
 assert.throws(()=>classicRows(new Uint8Array(15)));
});
test('close waits for read, wipes request key and retries failed antenna cleanup',async()=>{
 let release,payload,cleanup=0;const calls=[];
 const session=new ClassicSession({command:async(cat,op,data)=>{calls.push(op);assert.equal(cat,0x12);if(op===4){payload=data;return new Promise(resolve=>release=resolve);}if(++cleanup===1)throw Error('busy');}});
 const reading=session.read(1,'FFFFFFFFFFFF');await turn();
 const closing=session.close();await turn();assert.deepEqual(calls,[4]);
 release(new Uint8Array(16));await reading;await assert.rejects(closing,/busy/);
 assert.ok(payload.every(value=>value===0));assert.equal(session.used,true);
 await session.close();assert.deepEqual(calls,[4,2,2]);assert.equal(session.used,false);
 await assert.rejects(session.read(0,'FFFFFFFFFFFF'),/closing/);
});
test('lost read reply still requires cleanup; passive session does not touch radio',async()=>{
 let calls=0;const session=new ClassicSession({command:async(_,op)=>{calls++;if(op===4)throw Error('timeout');}});
 await session.recover();assert.equal(calls,0);
 await assert.rejects(session.read(0,'FFFFFFFFFFFF'),/timeout/);await session.close();assert.equal(calls,2);
});
test('dialog is passive, suppresses duplicate reads and discards late response after disconnect',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let release,calls=0;
 link.command=async()=>{calls++;return new Promise(resolve=>release=resolve);};
 try{
 const done=showClassicReader(link),dialog=body.children[0],query=selector=>dialog.querySelector(selector);
 assert.equal(calls,0);query('[data-block]').value='5';query('[data-key]').value='FFFFFFFFFFFF';
 const event={preventDefault(){}};const pending=query('[data-form]').onsubmit(event);await turn();
 await query('[data-form]').onsubmit(event);assert.equal(calls,1);
 let finished=false;done.then(()=>{finished=true;});
 link.connected=false;link.dispatchEvent(new Event('disconnected'));await turn();
 assert.equal(query('[data-key]').value,'');assert.equal(finished,false);
 assert.equal(query('[data-read]').disabled,true);assert.equal(query('[data-close]').disabled,true);
 release(new Uint8Array(16));await pending;await done;assert.ok(dialog.removed);
 assert.equal(query('[data-bytes]').children.length,0);assert.equal(calls,1);
 }finally{globalThis.document=previous;}
});

test('disconnect drains a failed read and clears the copied key before resolving',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let reject,payload;
 link.command=async(_,op,data)=>{assert.equal(op,4);payload=data;return new Promise((resolve,no)=>reject=no);};
 try{
  const done=showClassicReader(link),dialog=body.children[0],query=selector=>dialog.querySelector(selector);
  query('[data-block]').value='1';query('[data-key]').value='FFFFFFFFFFFF';
  const pending=query('[data-form]').onsubmit({preventDefault(){}});await turn();
  link.connected=false;link.dispatchEvent(new Event('disconnected'));
  reject(Error('transport closed'));await pending;await done;
  assert.ok(payload.every(value=>value===0));assert.ok(dialog.removed);
  assert.equal(query('[data-bytes]').children.length,0);
 }finally{globalThis.document=previous;}
});


test('Classic writes reject manufacturer, trailers and malformed data before any command',()=>{
 const bytes='000102030405060708090A0B0C0D0E0F';
 assert.deepEqual([...encodeClassicWrite(1,'FFFFFFFFFFFF',bytes)],[1,255,255,255,255,255,255,...Array.from({length:16},(_,i)=>i)]);
 for(const block of [-1,0,3,7,63,64,1.5])assert.throws(()=>encodeClassicWrite(block,'FFFFFFFFFFFF',bytes));
 for(const data of ['',bytes.slice(2),bytes+'00','GG'+bytes.slice(2)])assert.throws(()=>encodeClassicWrite(1,'FFFFFFFFFFFF',data));
});
test('Classic write clears request bytes after failure and close drains before cleanup',async()=>{
 let rejectWrite,payload;const calls=[];
 const session=new ClassicSession({command:async(_,op,data)=>{
  calls.push(op);if(op===5){payload=data;return new Promise((_,reject)=>rejectWrite=reject);}return new Uint8Array();
 }});
 const writing=session.write(1,'FFFFFFFFFFFF','00'.repeat(16));await turn();
 const closing=session.close();await turn();assert.deepEqual(calls,[5]);
 rejectWrite(Error('reply lost'));await assert.rejects(writing,/reply lost/);await closing;
 assert.ok(payload.every(value=>value===0));assert.deepEqual(calls,[5,2]);
 await assert.rejects(session.write(1,'FFFFFFFFFFFF','00'.repeat(16)),/closing/);
});
test('Classic write rejects a malformed acknowledgement instead of claiming verification',async()=>{
 const session=new ClassicSession({command:async()=>Uint8Array.of(0)});
 await assert.rejects(session.write(1,'FFFFFFFFFFFF','00'.repeat(16)),/acknowledgement/);
});
test('Classic editor consumes confirmation and resets it when data changes',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];link.command=async(_,op)=>{calls.push(op);return new Uint8Array();};
 try{
  const done=showClassicReader(link),d=body.children[0],q=selector=>d.querySelector(selector);
  q('[data-block]').value='1';q('[data-key]').value='FFFFFFFFFFFF';q('[data-data]').value='00'.repeat(16);
  await q('[data-write]').onclick();assert.equal(calls.length,0);
  q('[data-confirm]').checked=true;q('[data-confirm]').onchange();assert.equal(q('[data-write]').disabled,false);
  q('[data-data]').oninput();assert.equal(q('[data-confirm]').checked,false);assert.equal(q('[data-write]').disabled,true);
  q('[data-confirm]').checked=true;await q('[data-write]').onclick();assert.deepEqual(calls,[5]);
  assert.equal(q('[data-confirm]').checked,false);assert.match(q('[data-status]').textContent,/Write verified/);
  await q('[data-close]').onclick();await done;assert.deepEqual(calls,[5,2]);assert.equal(q('[data-data]').value,'');
 }finally{globalThis.document=previous;}
});
