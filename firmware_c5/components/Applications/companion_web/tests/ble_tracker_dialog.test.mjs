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
import {showTracker} from '../src/ble_tracker_dialog.mjs';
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

function scan(){const b=new Uint8Array(172);b.set([1,2,3,4,5,6],160);return b;}
function status(age=0){const b=Uint8Array.of(1,1,1,201,1,2,3,4,5,6,0,0,0,0);new DataView(b.buffer).setUint32(10,age,true);return b;}
function clock(){let next;return {schedule(fn){next=fn;return 1;},cancel(){next=null;},async tick(){const fn=next;next=null;fn?.();await turn();},get pending(){return !!next;}};}
test('Close during start drains response and sends stop before removing the dialog',async()=>{
 let ack;const calls=[],env=fixture(async(c,o)=>{calls.push(o);if(o===0x5c)return new Promise(r=>ack=r);return new Uint8Array();}),time=clock();
 try{const done=showTracker(env.link,scan(),time),d=env.body.children[0];await turn();d.querySelector('[data-close]').onclick();await turn();assert.equal(d.removed,undefined);ack(new Uint8Array());await done;assert.deepEqual(calls,[0x5c,0x5d]);assert.ok(d.removed);assert.equal(time.pending,false);}finally{env.restore();}
});
test('fresh samples become missing and leave a gap when their age exceeds the threshold',async()=>{
 let age=0;const env=fixture(async(c,o)=>o===0x7b?status(age):new Uint8Array()),time=clock();
 try{const done=showTracker(env.link,scan(),time),d=env.body.children[0];await turn();assert.equal(d.querySelector('[data-rssi]').textContent,'-55 dBm');age=1600;await time.tick();assert.equal(d.querySelector('[data-rssi]').textContent,'—');assert.match(d.querySelector('[data-sample]').textContent,/No recent advertisement/);assert.equal(d.querySelector('[data-trace]').d,'M0.0,38.9');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('failed stop retains modal and permits retry without restarting the tracker',async()=>{
 let fail=true;const calls=[],env=fixture(async(c,o)=>{calls.push(o);if(o===0x5d&&fail)throw Error('Timeout');return o===0x7b?status():new Uint8Array();}),time=clock();
 try{const done=showTracker(env.link,scan(),time),d=env.body.children[0];await turn();d.querySelector('[data-close]').onclick();await turn();assert.equal(d.open,true);assert.equal(d.querySelector('[data-stop]').textContent,'Retry stop');assert.equal(time.pending,false);fail=false;d.querySelector('[data-stop]').onclick();await done;assert.equal(calls.filter(o=>o===0x5c).length,1);assert.equal(calls.filter(o=>o===0x5d).length,2);}finally{env.restore();}
});
for(const reconnect of [false,true])test(`disconnect during pending stop drains rejection (reconnect=${reconnect})`,async()=>{
 let rejectStop;const calls=[],env=fixture(async(c,o)=>{calls.push(o);if(o===0x5d)return new Promise((resolve,reject)=>rejectStop=reject);return o===0x7b?status():new Uint8Array();}),time=clock();
 try{const done=showTracker(env.link,scan(),time),d=env.body.children[0];await turn();d.querySelector('[data-stop]').onclick();await turn();env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));if(reconnect){env.link.connected=true;env.link.dispatchEvent(new Event('connected'));}rejectStop(Error('Disconnected'));await done;assert.ok(d.removed);assert.equal(calls.filter(o=>o===0x5d).length,1);}finally{env.restore();}
});
