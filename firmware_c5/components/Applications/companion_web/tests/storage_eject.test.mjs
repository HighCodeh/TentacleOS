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
import {showStorageEject,showStorageRemount} from '../src/storage_eject.mjs';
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
test('eject requires confirmation and never repeats a completed request',async()=>{
 let calls=0;const env=fixture(async(cat,op,p)=>{calls++;assert.equal(cat,0);assert.equal(op,0x7a);assert.deepEqual(p,Uint8Array.of(1));return new Uint8Array(4);});
 try{const done=showStorageEject(env.link),d=env.body.children[0];assert.equal(calls,0);await d.querySelector('[data-eject]').onclick();assert.match(d.querySelector('[data-status]').textContent,/You can remove/);await d.querySelector('[data-eject]').onclick();assert.equal(calls,1);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('eject propagates native refusal and does not claim success',async()=>{
 const env=fixture(async()=>Uint8Array.of(3,1,0,0));
 try{const done=showStorageEject(env.link),d=env.body.children[0];await d.querySelector('[data-eject]').onclick();assert.match(d.querySelector('[data-status]').textContent,/Ejection failed.*103/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('eject disconnect waits for an outstanding command without resubmission',async()=>{
 let release,finished=false,calls=0;const env=fixture(()=>{calls++;return new Promise(resolve=>release=resolve);});
 try{const done=showStorageEject(env.link).then(()=>finished=true),d=env.body.children[0];const request=d.querySelector('[data-eject]').onclick();env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(new Uint8Array(4));await request;await done;assert.equal(calls,1);assert.ok(d.removed);assert.doesNotMatch(d.querySelector('[data-status]').textContent,/You can remove/);}finally{env.restore();}
});

test('remount requires confirmation, uses its own operation and checks the result',async()=>{
 let calls=0;const env=fixture(async(cat,op,p)=>{calls++;assert.equal(cat,0);assert.equal(op,0x7b);assert.deepEqual(p,Uint8Array.of(1));return new Uint8Array(4);});
 try{const done=showStorageRemount(env.link),d=env.body.children[0];assert.equal(calls,0);assert.equal(d.querySelector('h2').textContent,'Remount microSD');await d.querySelector('[data-eject]').onclick();assert.match(d.querySelector('[data-status]').textContent,/remounted/);await d.querySelector('[data-eject]').onclick();assert.equal(calls,1);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('remount failure remains visible without a second automatic request',async()=>{
 let calls=0;const env=fixture(async()=>{calls++;return Uint8Array.of(3,1,0,0);});
 try{const done=showStorageRemount(env.link),d=env.body.children[0];await d.querySelector('[data-eject]').onclick();assert.match(d.querySelector('[data-status]').textContent,/Remount failed/);await d.querySelector('[data-eject]').onclick();assert.equal(calls,1);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
