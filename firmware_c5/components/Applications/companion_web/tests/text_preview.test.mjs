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
import {previewTextFile} from '../src/text_preview.mjs';
class Element {
 constructor(){this.children=[];this.listeners={};this.nodes=new Map();this.hidden=false;this.disabled=false;this.classList={add(){}};}
 append(...items){this.children.push(...items);}
 replaceChildren(...items){this.children=items;}
 get childElementCount(){return this.children.length;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 querySelectorAll(){return ['[data-up]','[data-prev]','[data-next]'].map(selector=>this.querySelector(selector));}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){}
 close(){this.listeners.close?.();}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function documentFixture(){
 const previous=globalThis.document;const body=new Element();
 globalThis.document={body,createElement:()=>new Element()};
 return {body,restore:()=>{globalThis.document=previous;}};
}

test('script review renders text literally without sending HID commands',async()=>{
 const doc=documentFixture(),source='<script>STRING test</script>',bytes=new TextEncoder().encode(source);
 try{
  const result=previewTextFile({connected:true,command:async(cat,op)=>{assert.equal(cat,0);assert.equal(op,0x42);return bytes;}},{path:'/sdcard/example.txt',size:bytes.length});
  const dialog=doc.body.children[0];await turn();assert.equal(dialog.querySelector('pre').textContent,source);assert.match(dialog.querySelector('.preview-status').textContent,/Read-only/);
  dialog.querySelector('button').onclick();await result;assert.equal(dialog.removed,true);
 }finally{doc.restore();}
});
test('script review bounds downloads and labels partial previews',async()=>{
 const doc=documentFixture();let total=0;
 try{
  const result=previewTextFile({connected:true,command:async(cat,op,data)=>{const view=new DataView(data.buffer,data.byteOffset);assert.equal(view.getUint32(0,true),total);const size=view.getUint16(4,true);total+=size;return new Uint8Array(size).fill(65);}},{path:'/sdcard/big.txt',size:1000000});
  const dialog=doc.body.children[0];await turn();assert.equal(total,65536);assert.match(dialog.querySelector('.preview-status').textContent,/not the complete file/);
  dialog.querySelector('button').onclick();await result;
 }finally{doc.restore();}
});
test('script review drains a pending read on cancel and never displays late data',async()=>{
 const doc=documentFixture();let reply,settled=false;
 try{
  const result=previewTextFile({connected:true,command:()=>new Promise(resolve=>reply=resolve)},{path:'/sdcard/cancel.txt',size:4000}).then(()=>settled=true);
  const dialog=doc.body.children[0];dialog.querySelector('button').onclick();await turn();assert.equal(settled,false);
  reply(new Uint8Array(3072).fill(65));await result;assert.equal(dialog.removed,true);assert.equal(dialog.querySelector('pre').textContent,undefined);
 }finally{doc.restore();}
});
test('script review shows binary/read failures with Close still usable',async()=>{
 for(const bytes of [Uint8Array.of(0),new Uint8Array()]){
  const doc=documentFixture();try{
   const result=previewTextFile({connected:true,command:async()=>bytes},{path:'/assets/storage/bad_usb_scripts/example.txt',size:1});
   const dialog=doc.body.children[0];await turn();assert.match(dialog.querySelector('.preview-status').textContent,/binary|changed/);assert.equal(dialog.querySelector('button').disabled,false);
   dialog.querySelector('button').onclick();await result;
  }finally{doc.restore();}
 }
});

for(const pending of [false,true])test(`text preview retires on disconnect, pending=${pending}`,async()=>{
 const doc=documentFixture(),link=new EventTarget();let reply,calls=0;
 link.connected=true;link.command=()=>{calls++;return pending?new Promise(resolve=>reply=resolve):Promise.resolve(Uint8Array.of(65));};
 try{
  const result=previewTextFile(link,{path:'/sdcard/log.txt',size:pending?4000:1});
  const dialog=doc.body.children[0];if(!pending)await turn();
  link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
  if(pending){assert.notEqual(dialog.removed,true);reply(new Uint8Array(3072).fill(65));}
  await result;assert.equal(dialog.removed,true);assert.equal(calls,1);
  if(pending)assert.equal(dialog.querySelector('pre').textContent,undefined);
 }finally{doc.restore();}
});
test('text preview rejects malformed UTF-8 rather than replacing bytes',async()=>{
 const doc=documentFixture();try{
  const result=previewTextFile({connected:true,command:async()=>Uint8Array.of(0xc3,0x28)},{path:'/sdcard/bad.txt',size:2});
  const dialog=doc.body.children[0];await turn();assert.match(dialog.querySelector('.preview-status').textContent,/not UTF-8/);
  dialog.querySelector('button').onclick();await result;
 }finally{doc.restore();}
});
test('partial text preview tolerates a UTF-8 character split at its byte limit',async()=>{
 const doc=documentFixture();let offset=0;
 try{
  const result=previewTextFile({connected:true,command:async(_,op,data)=>{
   assert.equal(op,0x42);const count=new DataView(data.buffer,data.byteOffset).getUint16(4,true),bytes=new Uint8Array(count).fill(65);
   offset+=count;if(offset===65536)bytes[bytes.length-1]=0xc3;return bytes;
  }},{path:'/sdcard/large.txt',size:65538});
  const dialog=doc.body.children[0];await turn();assert.equal(dialog.querySelector('pre').textContent.length,65535);
  assert.match(dialog.querySelector('.preview-status').textContent,/not the complete file/);dialog.querySelector('button').onclick();await result;
 }finally{doc.restore();}
});
