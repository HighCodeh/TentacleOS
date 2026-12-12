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
import {showWallpaper} from '../src/wallpaper_dialog.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='0';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command){
 const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout,confirm:globalThis.confirm},body=new Element(),timers=new Map();let token=0;
 globalThis.confirm=()=>true;globalThis.document={body,createElement:tag=>new Element(tag)};globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=command;
 return {body,timers,link,restore(){Object.assign(globalThis,old);}};
}
const settle=async()=>{await turn();await turn();};
test('wallpaper dialog loads preferences without starting validation and saves explicitly',async()=>{
 const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x70)return Uint8Array.of(0,0,20,1,0,0);if(op===0x71)return Uint8Array.of(1,0,0,0);if(op===0x72)return new Uint8Array(5);return Uint8Array.of(0);});
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();assert.deepEqual(calls,[0x70]);assert.equal(dialog.querySelector('[data-fields]').disabled,false);dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.deepEqual(calls,[0x70,0x71,0x72,0x73,0x70]);assert.match(dialog.querySelector('[data-status]').textContent,/validated and saved/);dialog.querySelector('[data-close]').onclick();await done;assert.equal(env.timers.size,0);}finally{env.restore();}
});
test('wallpaper closing during queued start drains and cancels without polling',async()=>{
 let accept;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x70)return Uint8Array.of(0,0,0,0,0,0);if(op===0x71)return new Promise(resolve=>accept=resolve);return Uint8Array.of(0);});
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();dialog.querySelector('[data-close]').onclick();await settle();assert.deepEqual(calls,[0x70,0x71]);accept(Uint8Array.of(1,0,0,0));await done;assert.deepEqual(calls,[0x70,0x71,0x73]);assert.equal(dialog.removed,true);}finally{env.restore();}
});
test('wallpaper decoder failure is visible and leaves Close usable',async()=>{
 const env=fixture(async(_,op)=>op===0x70?Uint8Array.of(0,0,0,0,0,0):op===0x71?Uint8Array.of(1,0,0,0):op===0x72?Uint8Array.of(0,255,255,255,255):Uint8Array.of(0));
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.match(dialog.querySelector('[data-status]').textContent,/not saved/);assert.equal(dialog.querySelector('[data-close]').disabled,false);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});

test('wallpaper read failure can retry without saving defaults',async()=>{
 let reads=0;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(++reads===1)throw new Error('Read timed out');return Uint8Array.of(0,0,37,1,0,0);});
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();assert.equal(dialog.querySelector('[data-fields]').disabled,true);assert.equal(dialog.querySelector('[data-retry]').hidden,false);dialog.querySelector('[data-retry]').onclick();await settle();assert.deepEqual(calls,[0x70,0x70]);assert.equal(dialog.querySelector('[data-dim]').value,'37');assert.equal(dialog.querySelector('[data-fields]').disabled,false);assert.equal(dialog.querySelector('[data-retry]').hidden,true);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('wallpaper close drains a pending retry and ignores its late result',async()=>{
 let reads=0,accept;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(++reads===1)throw new Error('Read timed out');return new Promise(resolve=>accept=resolve);});
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('[data-retry]').onclick();dialog.querySelector('[data-retry]').onclick();await settle();assert.deepEqual(calls,[0x70,0x70]);dialog.querySelector('[data-close]').onclick();await settle();assert.equal(dialog.open,true);accept(Uint8Array.of(0,0,37,1,0,0));await done;assert.equal(dialog.querySelector('[data-fields]').disabled,true);assert.equal(dialog.removed,true);assert.deepEqual(calls,[0x70,0x70]);}finally{env.restore();}
});

test('wallpaper terminal validation failure permits another file after confirmed cleanup',async()=>{
 let starts=0;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x70)return Uint8Array.of(0,0,0,0,0,0);if(op===0x71)return Uint8Array.of(++starts,0,0,0);if(op===0x72)return starts===1?Uint8Array.of(0,255,255,255,255):new Uint8Array(5);return Uint8Array.of(0);});
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.equal(dialog.querySelector('[data-fields]').disabled,false);assert.match(dialog.querySelector('[data-status]').textContent,/not saved/);assert.doesNotMatch(dialog.querySelector('[data-status]').textContent,/Close to release/);dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.equal(starts,2);assert.deepEqual(calls,[0x70,0x71,0x72,0x73,0x71,0x72,0x73,0x70]);assert.match(dialog.querySelector('[data-status]').textContent,/validated and saved/);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('wallpaper failed cleanup keeps editing blocked until Close succeeds',async()=>{
 let canClose=false;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x70)return Uint8Array.of(0,0,0,0,0,0);if(op===0x71)return Uint8Array.of(1,0,0,0);if(op===0x72)return Uint8Array.of(0,255,255,255,255);if(!canClose)throw new Error('Cleanup timeout');return Uint8Array.of(0);});
 try{const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.equal(dialog.querySelector('[data-fields]').disabled,true);assert.match(dialog.querySelector('[data-status]').textContent,/Close to release/);dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.equal(calls.filter(op=>op===0x71).length,1);canClose=true;dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});

test('wallpaper disconnect during validation closes dialog and cannot cancel a new session',async()=>{
 let accept;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x70)return Uint8Array.of(0,0,0,0,0,0);if(op===0x71)return new Promise(resolve=>accept=resolve);throw Error('Unexpected command after disconnect');});
 try{
  const done=showWallpaper(env.link),dialog=env.body.children[0];await settle();
  dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));
  env.link.connected=true;accept(Uint8Array.of(1,0,0,0));await done;await settle();
  assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
  assert.deepEqual(calls,[0x70,0x71]);
 }finally{env.restore();}
});
