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
import {showLoRaLab} from '../src/lora_lab_dialog.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='0';this.checked=false;}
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

test('Radio Lab opens passively, paints a bounded snapshot and stops before closing',async()=>{
 const calls=[],snapshot=new Uint8Array(53);snapshot[0]=1;snapshot[1]=2;snapshot[2]=1;snapshot[12]=1;new DataView(snapshot.buffer).setInt16(20,-100,true);
 const env=fixture(async(_,op)=>{calls.push(op);return op===0x1B?snapshot:op===0x1A?Uint8Array.of(0):new Uint8Array();});
 try{const done=showLoRaLab(env.link),dialog=env.body.children[0];await settle();assert.equal(calls.length,0);
 dialog.querySelector('[data-frequency]').value='433920000';dialog.querySelector('[data-start]').onclick();await settle();assert.deepEqual(calls,[0x19]);assert.ok(dialog.querySelector('[data-config]').disabled);
 const [id,poll]=env.timers.entries().next().value;env.timers.delete(id);await poll();assert.equal(dialog.querySelector('[data-rssi]').textContent,'RSSI -100 dBm');assert.match(dialog.querySelector('[data-trace]').points,/0,56/);
 dialog.querySelector('[data-close]').onclick();await done;assert.equal(calls.at(-1),0x1A);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
test('Radio Lab Close drains a pending start and permits retry after failed cleanup',async()=>{
 let release,fail=true;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x19)return new Promise(resolve=>release=resolve);if(fail)throw Error('Cleanup failed');return Uint8Array.of(0);});
 try{const done=showLoRaLab(env.link),dialog=env.body.children[0];dialog.querySelector('[data-frequency]').value='433920000';dialog.querySelector('[data-start]').onclick();await settle();dialog.querySelector('[data-close]').onclick();await settle();assert.deepEqual(calls,[0x19]);release(new Uint8Array());await settle();assert.ok(dialog.open);assert.match(dialog.querySelector('[data-status]').textContent,/Cleanup failed/);fail=false;dialog.querySelector('[data-close]').onclick();await done;assert.equal(env.timers.size,0);
 }finally{env.restore();}
});

test('reset during a pending snapshot discards the old reading and leaves only one poll',async()=>{
 let release;const snapshot=new Uint8Array(53);snapshot[0]=1;snapshot[1]=2;snapshot[2]=1;snapshot[12]=1;new DataView(snapshot.buffer).setInt16(20,-90,true);
 const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x1B)return new Promise(resolve=>release=resolve);return op===0x1A?Uint8Array.of(0):new Uint8Array();});
 try{const done=showLoRaLab(env.link),dialog=env.body.children[0];dialog.querySelector('[data-frequency]').value='433920000';dialog.querySelector('[data-start]').onclick();await settle();
 const [id,poll]=env.timers.entries().next().value;env.timers.delete(id);const reading=poll();await settle();dialog.querySelector('[data-reset]').onclick();await settle();assert.deepEqual(calls,[0x19,0x1B]);
 release(snapshot);await reading;await settle();assert.deepEqual(calls,[0x19,0x1B,0x1C]);assert.equal(env.timers.size,1);assert.notEqual(dialog.querySelector('[data-rssi]').textContent,'RSSI -90 dBm');
 dialog.querySelector('[data-close]').onclick();await done;assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
