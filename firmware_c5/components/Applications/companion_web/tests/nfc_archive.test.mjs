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
import {describeNFCArchive,showNFCArchive} from '../src/nfc_archive.mjs';
import {encodeArchiveDelete} from '../src/nfc_archive_delete.mjs';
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


const encode=text=>new TextEncoder().encode(text);
const capture='Filetype: Flipper NFC device\nVersion: 4\nDevice type: Mifare Classic\nUID: 00 01 02 03\nBlock 0: ?? ??\n';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
test('archive metadata preserves unknown bytes without claiming completeness',()=>{
 const result=describeNFCArchive(encode(capture));assert.equal(result.text,capture);assert.deepEqual(result.fields.at(-1),['UID','00 01 02 03']);
 assert.equal(describeNFCArchive(encode('Filetype: Highboy NFC capture\r\n# UID: ignored\r\nUID: 12 34\r\n')).fields.length,2);
});
test('archive rejects invalid encodings, binary, oversize and ambiguous identity',()=>{
 for(const value of [new Uint8Array(65537),Uint8Array.of(0),Uint8Array.of(255),encode('Filetype: other'),encode(capture+'UID: 12 34\n'),encode(capture+'SAK: '+ 'a'.repeat(161))])assert.throws(()=>describeNFCArchive(value));
});
function fixture(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();link.connected=true;link.command=command;return {body,link,restore(){globalThis.document=old;}};}
test('archive renders file values as text without automatic mutations',async()=>{
 const bytes=encode(capture.replace('Mifare Classic','<img src=x>')),env=fixture(async(_,op)=>{assert.equal(op,0x42);return bytes;});
 try{const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/test.nfc',size:bytes.length});await turn();const dialog=env.body.children[0];
 assert.equal(dialog.querySelector('[data-fields]').children[2].children[1].textContent,'<img src=x>');
 assert.equal(dialog.querySelector('[data-content]').textContent,new TextDecoder().decode(bytes));
 dialog.querySelector('[data-close]').onclick();await done;assert.ok(dialog.removed);
 }finally{env.restore();}
});
test('disconnect discards a late archive response and never populates removed dialog',async()=>{
 let release;const env=fixture(()=>new Promise(resolve=>release=resolve));const bytes=encode(capture);
 try{const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/test.nfc',size:bytes.length});const dialog=env.body.children[0];env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));release(bytes);await done;assert.ok(dialog.removed);assert.equal(dialog.querySelector('[data-fields]').children.length,0);
 }finally{env.restore();}
});
test('archive rename completes its storage ticket before closing the stale preview',async()=>{
 const bytes=encode(capture),calls=[];let release;
 const env=fixture(async(_,op)=>{calls.push(op);if(op===0x42)return bytes;if(op===0x14)return Uint8Array.of(1,0,0,0);return new Promise(resolve=>release=resolve);});
 try{
  let finished=false;const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/test.nfc',size:bytes.length}).then(()=>finished=true);
  await turn();const parent=env.body.children[0];const childDone=parent.querySelector('[data-rename]').onclick();const child=env.body.children[1];
  child.querySelector('[data-stem]').value='renamed';child.querySelector('[data-delete]').onclick();await turn();
  child.querySelector('[data-close]').onclick();assert.equal(finished,false);assert.ok(parent.open);assert.ok(child.open);
  release(new Uint8Array(6));await childDone;await done;assert.ok(parent.removed);assert.deepEqual(calls,[0x42,0x14,0x12]);
 }finally{env.restore();}
});

test('archive download reuses original bytes and retires its object URL without more device reads',async()=>{
 const bytes=encode(capture),create=URL.createObjectURL,revoke=URL.revokeObjectURL,timeout=globalThis.setTimeout;
 let requests=0,exported,revoked,retire,clicked;
 const env=fixture(async()=>{requests++;return bytes;});
 const createElement=globalThis.document.createElement;
 globalThis.document.createElement=tag=>{const element=createElement(tag);if(tag==='a')element.click=()=>clicked=element;return element;};
 URL.createObjectURL=blob=>{exported=blob;return 'blob:nfc-test';};URL.revokeObjectURL=url=>revoked=url;
 globalThis.setTimeout=callback=>{retire=callback;return 1;};
 try{
  const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/original.nfc',size:bytes.length});
  const dialog=env.body.children[0];dialog.querySelector('[data-download]').onclick();assert.equal(exported,undefined);
  await turn();dialog.querySelector('[data-download]').onclick();
  assert.deepEqual(new Uint8Array(await exported.arrayBuffer()),bytes);assert.equal(requests,1);
  assert.equal(clicked.download,'original.nfc');assert.equal(clicked.href,'blob:nfc-test');assert.ok(clicked.removed);
  assert.equal(revoked,undefined);retire();assert.equal(revoked,'blob:nfc-test');
  dialog.querySelector('[data-close]').onclick();await done;
 }finally{URL.createObjectURL=create;URL.revokeObjectURL=revoke;globalThis.setTimeout=timeout;env.restore();}
});

test('archive deletion requires confirmation and waits for native cleanup before retiring preview',async()=>{
 const bytes=encode(capture),calls=[];let release;
 const env=fixture(async(_,op,payload)=>{calls.push([op,[...payload]]);if(op===0x42)return bytes;if(op===0x15)return Uint8Array.of(9,0,0,0);return new Promise(resolve=>release=resolve);});
 try{
  let finished=false;const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/test.nfc',size:bytes.length}).then(()=>finished=true);
  await turn();const parent=env.body.children[0],childDone=parent.querySelector('[data-delete]').onclick(),child=env.body.children[1];
  assert.equal(calls.length,1);child.querySelector('[data-delete]').onclick();await turn();
  assert.deepEqual(calls[1],[0x15,[8,...encode('test.nfc')]]);
  child.querySelector('[data-close]').onclick();assert.equal(finished,false);
  release(new Uint8Array(6));await childDone;await done;assert.ok(parent.removed);
 }finally{env.restore();}
});

test('archive deletion bounds the NFC library filename',()=>{
 for(const path of ['/sdcard/other/test.nfc','/sdcard/nfc/dumps/../test.nfc','/sdcard/nfc/dumps/a/b.nfc','/sdcard/nfc/dumps/test.bin','/sdcard/nfc/dumps/a\0.nfc','/sdcard/nfc/dumps/'+ 'a'.repeat(128)+'.nfc'])assert.throws(()=>encodeArchiveDelete(path));
 assert.deepEqual([...encodeArchiveDelete('/sdcard/nfc/dumps/é.nfc')],[6,195,169,46,110,102,99]);
});


test('malformed NFC files remain downloadable and deletable after a complete read',async()=>{
 const bytes=encode('Filetype: broken archive\n'),calls=[];
 const env=fixture(async(_,op)=>{calls.push(op);return bytes;});
 try{
  const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/broken.nfc',size:bytes.length});await turn();
  const parent=env.body.children[0];assert.match(parent.querySelector('[data-status]').textContent,/Unsupported/);
  assert.equal(parent.querySelector('[data-download]').disabled,false);assert.equal(parent.querySelector('[data-delete]').disabled,false);
  const deleting=parent.querySelector('[data-delete]').onclick(),child=env.body.children[1];
  child.querySelector('[data-close]').onclick();await deleting;
  assert.ok(parent.open);assert.deepEqual(calls,[0x42]);
  parent.querySelector('[data-close]').onclick();await done;
 }finally{env.restore();}
});

test('failed archive transfer cannot open a mutation dialog',async()=>{
 const env=fixture(async()=>{throw Error('SD read failed');});
 try{
  const done=showNFCArchive(env.link,{path:'/sdcard/nfc/dumps/test.nfc',size:10});await turn();
  const parent=env.body.children[0];await parent.querySelector('[data-delete]').onclick();
  assert.equal(env.body.children.length,1);assert.match(parent.querySelector('[data-status]').textContent,/SD read failed/);
  parent.querySelector('[data-close]').onclick();await done;
 }finally{env.restore();}
});
