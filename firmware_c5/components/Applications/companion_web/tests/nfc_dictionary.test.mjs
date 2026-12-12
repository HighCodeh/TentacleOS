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
import {dictionaryKey,dictionaryStatus,dictionaryPage,NfcDictionarySession,showNfcDictionary} from '../src/nfc_dictionary.mjs';
const status=(count=20,busy=false)=>{const b=new Uint8Array(12),v=new DataView(b.buffer);v.setUint32(0,7,true);b[4]=Number(busy);v.setUint16(6,count,true);return b;};
test('keys accept native separators and reject truncated or invalid input',()=>{
 assert.deepEqual([...dictionaryKey('AA:bb-CC DD ee FF')],[170,187,204,221,238,255]);
 for(const value of ['',null,'GG0011223344','00112233445566','0x001122334455'])assert.throws(()=>dictionaryKey(value));
});
test('dictionary status and pages validate ticket, count and lengths',()=>{
 assert.equal(dictionaryStatus(status(),7).count,20);assert.throws(()=>dictionaryStatus(status(),8));assert.throws(()=>dictionaryStatus(status(385),7));
 const b=new Uint8Array(32),v=new DataView(b.buffer);v.setUint32(0,7,true);v.setUint16(4,16,true);v.setUint16(6,4,true);
 assert.equal(dictionaryPage(b,7,16,20).length,4);assert.throws(()=>dictionaryPage(b,7,0,20));assert.throws(()=>dictionaryPage(b.subarray(0,31),7,16,20));
});
test('addition waits for confirmed status and wipes transport payload',async()=>{
 let sent,reads=0;
 const link={connected:true,command:async(c,op,p)=>{assert.equal(c,0x12);if(op===0x48)return Uint8Array.of(7,0,0,0);if(op===0x49)return status(reads++?21:20);if(op===0x4c){sent=p;assert.deepEqual([...p.slice(4)],[0,17,34,51,68,85]);return new Uint8Array();}return Uint8Array.of(0);}};
 const session=new NfcDictionarySession(link);await session.start();await session.waitReady();await session.add('001122334455');assert.equal(session.ready,false);assert.ok(sent.every(value=>value===0));assert.equal((await session.waitReady()).count,21);await session.close();assert.equal(session.attempted,false);
});
test('close waits for initialization and retries pending cleanup',async()=>{
 let finish,stops=0;const link={connected:true,command:async(c,op)=>{if(op===0x48)return new Promise(resolve=>finish=resolve);assert.equal(op,0x4a);return Uint8Array.of(stops++===0?1:0);}};
 const session=new NfcDictionarySession(link),starting=session.start();await Promise.resolve();const closing=session.close({wait:async()=>{}});finish(Uint8Array.of(7,0,0,0));await starting;await closing;assert.equal(stops,2);await assert.rejects(session.add('001122334455'));
});
test('failed status invalidates readiness',async()=>{
 let fail=false;const session=new NfcDictionarySession({connected:true,command:async(c,op)=>{if(op===0x48)return Uint8Array.of(7,0,0,0);if(fail)throw Error('lost');return status();}});
 await session.start();await session.status();assert.equal(session.ready,true);fail=true;await assert.rejects(session.status());assert.equal(session.ready,false);
});

const turn=()=>new Promise(resolve=>setImmediate(resolve));
function eventLink(command){const link=new EventTarget();link.connected=true;link.command=command;return link;}
function reconnect(link){link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;}
test('dictionary rejects a late start and cannot resume on a replacement connection',async()=>{
 let reply,calls=0;const link=eventLink(async()=>{calls++;return new Promise(resolve=>reply=resolve);});
 const session=new NfcDictionarySession(link),pending=session.start();await turn();reconnect(link);
 reply(Uint8Array.of(7,0,0,0));await assert.rejects(pending,/connection ended/);
 assert.equal(session.ticket,0);assert.equal(session.ready,false);
 await session.close();assert.equal(calls,1);session.dispose();
});
test('queued key addition is not sent after disconnect and a late page is discarded',async()=>{
 let reply,calls=[];
 const link=eventLink(async(_,op)=>{calls.push(op);if(op===0x48)return Uint8Array.of(7,0,0,0);if(op===0x49)return status(1);return new Promise(resolve=>reply=resolve);});
 const session=new NfcDictionarySession(link);await session.start();await session.status();
 const page=session.page(0);await turn();const add=session.add('001122334455');
 const rejectedPage=assert.rejects(page,/connection ended/),rejectedAdd=assert.rejects(add,/connection ended/);
 reconnect(link);reply(new Uint8Array(14));await rejectedPage;await rejectedAdd;
 assert.deepEqual(calls,[0x48,0x49,0x4b]);await session.close();session.dispose();
});
test('dictionary cleanup never repeats a stop on a replacement connection',async()=>{
 const calls=[];const link=eventLink(async(_,op)=>{calls.push(op);return op===0x48?Uint8Array.of(7,0,0,0):Uint8Array.of(1);});
 const session=new NfcDictionarySession(link);await session.start();
 await assert.rejects(session.close({wait:async()=>reconnect(link)}),/connection ended/);
 assert.deepEqual(calls,[0x48,0x4a]);await session.close();session.dispose();
});
class Element{
 constructor(){this.nodes=new Map();this.children=[];this.listeners={};this.value='';}
 querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
test('dictionary dialog clears entered key immediately and drains pending start on disconnect',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 let reply,calls=0;const link=eventLink(async()=>{calls++;return new Promise(resolve=>reply=resolve);});
 try{
  const done=showNfcDictionary(link);await turn();const dialog=body.children[0];
  dialog.querySelector('[data-key]').value='001122334455';reconnect(link);
  assert.equal(dialog.querySelector('[data-key]').value,'');assert.equal(dialog.open,true);
  reply(Uint8Array.of(7,0,0,0));await done;
  assert.equal(dialog.removed,true);assert.equal(calls,1);
 }finally{globalThis.document=previous;}
});
