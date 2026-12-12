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
import {parseNFCLibrary,showNFCLibrary} from '../src/nfc_library.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.dataset={};this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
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
function record(){const bytes=new Uint8Array(52);bytes[0]=1;bytes[1]=1;bytes.set(new TextEncoder().encode('<Card>'),3);bytes[35]=6;bytes[36]=4;bytes.set([1,2,3,4],37);bytes[47]=4;bytes[49]=8;bytes[51]=4;return bytes;}
test('native library metadata decodes wire geometry and rejects malformed records',()=>{
 const cards=parseNFCLibrary(record());assert.equal(cards[0].name,'<Card>');assert.equal(cards[0].protocol,'MIFARE Classic');assert.equal(cards[0].uid,'01 02 03 04');assert.equal(cards[0].payload,1024);
 assert.deepEqual(parseNFCLibrary(Uint8Array.of(1,0)),[]);
 for(const [offset,value] of [[0,2],[1,17],[2,1],[36,0],[36,11],[51,9]]){const data=record();data[offset]=value;assert.throws(()=>parseNFCLibrary(data));}
 const bad=record();bad.fill(65,3,35);assert.throws(()=>parseNFCLibrary(bad));assert.throws(()=>parseNFCLibrary(record().slice(0,-1)));
});
test('library can retry a failed read, displays metadata safely, and unregisters on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();let calls=0;link.command=async(category,op)=>{assert.equal(category,0x12);assert.equal(op,0x10);if(++calls===1)throw Error('NVS read failed');return record();};
 try{const done=showNFCLibrary(link),dialog=body.children[0],q=s=>dialog.querySelector(s);await turn();assert.match(q('[data-status]').textContent,/unavailable/);assert.equal(q('[data-cards]').children.length,0);
 await q('[data-refresh]').onclick();const row=q('[data-cards]').children[0];assert.equal(row.children[0].textContent,'<Card>');assert.equal(row.children[1].textContent,'MIFARE Classic');assert.equal(row.children[2].textContent,'01 02 03 04');assert.equal(row['aria-pressed'],'false');row.onclick();assert.equal(row['aria-pressed'],'true');assert.equal(q('[data-selected]').textContent,'<Card>');assert.equal(q('[data-hint]').hidden,true);assert.equal(q('[data-details]').children[2].children[1].textContent,'01 02 03 04');q('[data-close]').onclick();await done;assert.ok(dialog.removed);
 }finally{globalThis.document=old;}
});
test('disconnect while listing suppresses late cards and waits for command settlement',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();let release;link.command=()=>new Promise(resolve=>release=resolve);
 try{const done=showNFCLibrary(link),dialog=body.children[0];link.dispatchEvent(new Event('disconnected'));release(record());await done;assert.equal(dialog.querySelector('[data-cards]').children.length,0);assert.ok(dialog.removed);
 }finally{globalThis.document=old;}
});

test('library keeps one selected card and clears details when refreshed',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const bytes=new Uint8Array(102);bytes.set(record());bytes[1]=2;bytes.set(record().subarray(2),52);bytes[52]=1;
 const link=new EventTarget();link.command=async()=>bytes;
 try{
  const done=showNFCLibrary(link),dialog=body.children[0],q=s=>dialog.querySelector(s);await turn();
  const [first,second]=q('[data-cards]').children;
  first.onclick();second.onclick();assert.equal(first['aria-pressed'],'false');assert.equal(second['aria-pressed'],'true');
  await q('[data-refresh]').onclick();assert.equal(q('[data-details]').children.length,0);assert.equal(q('[data-delete]').hidden,true);assert.equal(q('[data-hint]').hidden,false);
  for(const row of q('[data-cards]').children)assert.equal(row['aria-pressed'],'false');
  q('[data-close]').onclick();await done;
 }finally{globalThis.document=old;}
});

test('library exposes saved identity or compatible-profile emulation for supported protocols',async()=>{
 const old=globalThis.document;
 try{
  for(const protocol of [5,11,12,6,10]){
   const body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
   const bytes=record();bytes[35]=protocol;
   const link=new EventTarget();link.command=async()=>bytes;
   const done=showNFCLibrary(link),dialog=body.children[0];await turn();
   dialog.querySelector('[data-cards]').children[0].onclick();
   assert.equal(dialog.querySelector('[data-emulate]').hidden,![5,6,7,8,11,12].includes(protocol));
   dialog.querySelector('[data-close]').onclick();await done;
  }
 }finally{globalThis.document=old;}
});


test('saved Classic identity reaches the locked load dialog only after catalog release',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let releaseCatalog;
 const filename='matching-card.nfc',name=new TextEncoder().encode(filename);
 const page=new Uint8Array(19+name.length);page[0]=1;page[2]=1;page[14]=1;page[18]=name.length;page.set(name,19);
 link.command=async(category,op,payload)=>{
  assert.equal(category,0x12);calls.push({op,payload});
  if(op===0x10)return record();
  if(op===0x58)return Uint8Array.of(1,0,0,0);
  if(op===0x59)return page;
  if(op===0x5a)return new Promise(resolve=>releaseCatalog=resolve);
  throw Error('Unexpected RF or file load command');
 };
 try{
  const done=showNFCLibrary(link),library=body.children[0];await turn();
  library.querySelector('[data-cards]').children[0].onclick();
  const operation=library.querySelector('[data-emulate]').onclick();await turn();
  const catalog=body.children[1];catalog.querySelector('[data-files]').children[0].onclick();await turn();
  assert.equal(body.children.length,2,'load screen must wait for catalog retirement');
  const start=calls.find(call=>call.op===0x58).payload;
  assert.equal(start[0],6);assert.equal(start[1],4);assert.deepEqual([...start.slice(2,6)],[1,2,3,4]);
  releaseCatalog(Uint8Array.of(0));await turn();
  const load=body.children[2];assert.ok(catalog.removed);
  assert.equal(load.querySelector('[data-type]').value,'6');
  assert.equal(load.querySelector('[data-type]').disabled,true);
  assert.equal(load.querySelector('[data-browse]').hidden,true);
  assert.equal(load.querySelector('[data-filename]').textContent,filename);
  assert.equal(load.querySelector('[data-start]').disabled,false);
  assert.equal(load.querySelector('[data-emulate]').disabled,true);
  assert.deepEqual(calls.map(call=>call.op),[0x10,0x58,0x59,0x5a]);
  await load.querySelector('[data-close]').onclick();await operation;
  library.querySelector('[data-close]').onclick();await done;
  assert.deepEqual(calls.map(call=>call.op),[0x10,0x58,0x59,0x5a,0x10]);
 }finally{globalThis.document=previous;}
});

test('disconnect during catalog retirement never opens a stale load screen',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let acknowledge;const calls=[];
 const name=new TextEncoder().encode('card.nfc'),page=new Uint8Array(19+name.length);page[0]=1;page[2]=1;page[14]=1;page[18]=name.length;page.set(name,19);
 link.command=async(category,op)=>{calls.push(op);if(op===0x10)return record();if(op===0x58)return Uint8Array.of(1,0,0,0);if(op===0x59)return page;if(op===0x5a)return new Promise(resolve=>acknowledge=resolve);throw Error('Unexpected command');};
 try{
  const done=showNFCLibrary(link),library=body.children[0];await turn();library.querySelector('[data-cards]').children[0].onclick();
  const operation=library.querySelector('[data-emulate]').onclick();await turn();const catalog=body.children[1];catalog.querySelector('[data-files]').children[0].onclick();await turn();
  link.connected=false;link.dispatchEvent(new Event('disconnected'));acknowledge(Uint8Array.of(0));await operation;await done;
  assert.ok(library.removed);assert.ok(catalog.removed);assert.equal(body.children.length,2);assert.deepEqual(calls,[0x10,0x58,0x59,0x5a]);
 }finally{globalThis.document=previous;}
});
