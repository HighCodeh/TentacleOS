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
import {showNFCRename,encodeRename} from '../src/nfc_rename.mjs';
import {showNFCArchiveCopy} from '../src/nfc_archive_copy.mjs';
import {parseDeleteStatus} from '../src/nfc_delete.mjs';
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


function fixture(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();link.connected=true;link.command=command;return {body,link,restore(){globalThis.document=old;}};}

const turn=()=>new Promise(resolve=>setImmediate(resolve));

const card={path:'/sdcard/nfc/dumps/card.nfc'};
function status(pending=false,error=0){const b=new Uint8Array(6);b[0]=Number(pending);new DataView(b.buffer).setInt32(2,error,true);return b;}
test('NFC rename requires explicit confirmation and displays completion only after status',async()=>{
 const calls=[],env=fixture(async(cat,op,data)=>{calls.push(op);assert.equal(cat,0x12);if(op===0x14){assert.deepEqual(data,encodeRename(card.path,'card'));return Uint8Array.of(1,0,0,0);}return status();});
 try{const done=showNFCRename(env.link,card),d=env.body.children[0];await turn();assert.equal(calls.length,0);assert.equal(d.querySelector('[data-name]').textContent,card.path);d.querySelector('[data-delete]').onclick();await turn();assert.deepEqual(calls,[0x14,0x12]);assert.equal(d.querySelector('[data-status]').textContent,'Capture renamed.');d.querySelector('[data-close]').onclick();assert.equal(await done,true);}finally{env.restore();}
});
test('closing during NFC start waits for cleanup and does not repeat rename',async()=>{
 let release;const calls=[],env=fixture(async(cat,op)=>{calls.push(op);if(op===0x14)return new Promise(resolve=>release=resolve);return status(false,259);});
 try{const done=showNFCRename(env.link,card),d=env.body.children[0];d.querySelector('[data-delete]').onclick();await turn();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(1,0,0,0));await done;assert.deepEqual(calls,[0x14,0x13]);assert.ok(d.removed);}finally{env.restore();}
});
test('lost start reply retains cleanup retry and never claims rename succeeded',async()=>{
 let failed=true;const calls=[],env=fixture(async(cat,op)=>{calls.push(op);if(op===0x14)throw Error('Lost reply');if(failed)throw Error('Cleanup timed out');return status();});
 try{const done=showNFCRename(env.link,card),d=env.body.children[0];d.querySelector('[data-delete]').onclick();await turn();assert.ok(d.querySelector('[data-delete]').disabled);d.querySelector('[data-close]').onclick();await turn();assert.ok(d.open);assert.match(d.querySelector('[data-status]').textContent,/Cleanup timed out/);failed=false;d.querySelector('[data-close]').onclick();await done;assert.deepEqual(calls,[0x14,0x13,0x13]);assert.doesNotMatch(d.querySelector('[data-status]').textContent,/Capture renamed/);}finally{env.restore();}
});
test('disconnect waits for a pending NFC reply and prevents more requests',async()=>{
 let release;const calls=[],env=fixture(async(cat,op)=>{calls.push(op);return new Promise(resolve=>release=resolve);});
 try{let finished=false;const done=showNFCRename(env.link,card).then(()=>finished=true),d=env.body.children[0];d.querySelector('[data-delete]').onclick();await turn();env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await turn();assert.ok(d.removed);assert.equal(finished,false);release(Uint8Array.of(1,0,0,0));await done;assert.deepEqual(calls,[0x14]);}finally{env.restore();}
});
test('NFC rename status rejects malformed payloads',()=>{
 for(const b of [new Uint8Array(5),Uint8Array.of(2,0,0,0,0,0),Uint8Array.of(0,2,0,0,0,0)])assert.throws(()=>parseDeleteStatus(b));
 assert.equal(parseDeleteStatus(status(false,257)).error,257);
});

test('rename validates native directory and UTF-8 byte limits before transmitting',()=>{
 assert.deepEqual(encodeRename(card.path,'new'),Uint8Array.of(8,3,...new TextEncoder().encode('card.nfcnew')));
 for(const name of ['', '../x', 'x/y', 'x\\y', ' x', 'x.', 'a'.repeat(32),'é'.repeat(16),'x\0y'])assert.throws(()=>encodeRename(card.path,name));
 for(const path of ['/sdcard/other/card.nfc','/sdcard/nfc/dumps/sub/card.nfc','/sdcard/nfc/dumps/../card.nfc'])assert.throws(()=>encodeRename(path,'new'));
});
test('cancelled mutation never reports rename success',async()=>{
 const env=fixture(async(_,op)=>op===0x14?Uint8Array.of(1,0,0,0):Uint8Array.of(0,1,0,0,0,0));
 try{const done=showNFCRename(env.link,card),d=env.body.children[0];d.querySelector('[data-delete]').onclick();await turn();assert.equal(d.querySelector('[data-status]').textContent,'Operation cancelled.');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});


test('archive copy waits for storage result and sends only the selected filename',async()=>{
 const calls=[],env=fixture(async(cat,op,data)=>{
  calls.push(op);assert.equal(cat,0x12);
  if(op===0x16){assert.deepEqual([...data],[8,...new TextEncoder().encode('card.nfc')]);return Uint8Array.of(2,0,0,0);}
  return status();
 });
 try{
  const done=showNFCArchiveCopy(env.link,card),d=env.body.children[0];assert.equal(calls.length,0);
  d.querySelector('[data-delete]').onclick();await turn();assert.deepEqual(calls,[0x16,0x12]);
  assert.match(d.querySelector('[data-status]').textContent,/Numbered copy saved/);
  d.querySelector('[data-close]').onclick();assert.equal(await done,true);
 }finally{env.restore();}
});
test('closing an archive copy waits for its in-flight start and cleanup',async()=>{
 let release;const calls=[],env=fixture(async(_,op)=>{
  calls.push(op);if(op===0x16)return new Promise(resolve=>release=resolve);return status(false,259);
 });
 try{
  const done=showNFCArchiveCopy(env.link,card),d=env.body.children[0];d.querySelector('[data-delete]').onclick();await turn();
  d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(2,0,0,0));await done;
  assert.deepEqual(calls,[0x16,0x13]);assert.ok(d.removed);
 }finally{env.restore();}
});
