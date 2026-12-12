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
import {parseStorageFormat,showStorageFormat} from '../src/storage_format.mjs';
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
function status({pending=false,percent=100,cancelled=false,error=0,read=8.5,write=3.25}={}){
 const b=new Uint8Array(7);b[0]=+pending;b[1]=percent;b[2]=+cancelled;const v=new DataView(b.buffer);v.setInt32(3,error,true);return b;
}
test('format status rejects malformed bounds',()=>{
 assert.equal(parseStorageFormat(status()).percent,100);
 for(const b of [new Uint8Array(6),status({percent:101})])assert.throws(()=>parseStorageFormat(b));
});
test('test starts only on request and presents checked completion',async()=>{
 let calls=0;const env=fixture(async(_,op)=>{calls++;return op===0x7c?Uint8Array.of(1,0,0,0):status();});
 try{const done=showStorageFormat(env.link,{wait:async()=>{}});const d=env.body.children[0];assert.equal(calls,0);d.querySelector('[data-confirm]').value='FORMAT';await d.querySelector('[data-start]').onclick();assert.equal(calls,2);assert.match(d.querySelector('[data-status]').textContent,/formatted and mounted/);assert.equal(d.querySelector('[data-start]').disabled,false);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('closing during start waits for cancellation cleanup',async()=>{
 let release,stops=0;const env=fixture((_,op,payload)=>{if(op===0x7c)return new Promise(resolve=>release=resolve);assert.equal(op,0x7e);assert.equal(payload.length,0);stops++;return Promise.resolve(status({pending:stops===1,percent:20,cancelled:true,error:stops===1?0:0x10c,read:0,write:0}));});
 try{const done=showStorageFormat(env.link,{wait:async()=>{}}),d=env.body.children[0];d.querySelector('[data-confirm]').value='FORMAT';const work=d.querySelector('[data-start]').onclick();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(1,0,0,0));await work;await done;assert.equal(stops,2);assert.ok(d.removed);}finally{env.restore();}
});
test('lost start reply retains cleanup requirement and retries a failed stop',async()=>{
 let stops=0;const env=fixture(async(_,op,payload)=>{if(op===0x7c)throw Error('Lost start reply');assert.equal(op,0x7e);assert.equal(payload.length,0);if(++stops===1)throw Error('Stop failed');return status({percent:0,cancelled:true,error:0x10c,read:0,write:0});});
 try{const done=showStorageFormat(env.link,{wait:async()=>{}}),d=env.body.children[0];d.querySelector('[data-confirm]').value='FORMAT';await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-start]').disabled,true);await d.querySelector('[data-close]').onclick();assert.ok(d.open);assert.match(d.querySelector('[data-status]').textContent,/Stop failed/);await d.querySelector('[data-cancel]').onclick();await done;assert.ok(d.removed);}finally{env.restore();}
});
test('disconnect suppresses late status and further commands',async()=>{
 let release,calls=0;const env=fixture((_,op)=>{calls++;if(op===0x7c)return Promise.resolve(Uint8Array.of(1,0,0,0));return new Promise(resolve=>release=resolve);});
 try{const done=showStorageFormat(env.link,{wait:async()=>{}}),d=env.body.children[0];d.querySelector('[data-confirm]').value='FORMAT';const work=d.querySelector('[data-start]').onclick();await turn();env.link.dispatchEvent(new Event('disconnected'));release(status());await work;await done;assert.equal(calls,2);assert.ok(d.removed);}finally{env.restore();}
});

test('format cannot start without explicit typed confirmation',async()=>{
 let calls=0;const env=fixture(async()=>{calls++;});
 try{const done=showStorageFormat(env.link),d=env.body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(calls,0);assert.match(d.querySelector('[data-status]').textContent,/Type FORMAT/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});

test('exFAT selection is sent explicitly and confirmation clears after success',async()=>{
 const env=fixture(async(_,op,payload)=>{if(op===0x7c){assert.deepEqual(payload,Uint8Array.of(1));return Uint8Array.of(2,0,0,0);}return status();});
 try{const done=showStorageFormat(env.link),d=env.body.children[0];d.querySelector('[data-mode]').value='1';d.querySelector('[data-confirm]').value='FORMAT';await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-confirm]').value,'');assert.match(d.querySelector('[data-status]').textContent,/formatted and mounted/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
