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
import {showRestart,showDeepSleep,showPowerOff,showC5Maintenance} from '../src/restart.mjs';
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

test('restart waits for acknowledgement before closing transport',async()=>{
 let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push([c,o,...p]);return new Promise(r=>ack=r);});
 env.link.close=async()=>{calls.push('close');env.link.connected=false;};
 try{const done=showRestart(env.link),d=env.body.children[0];const request=d.querySelector('[data-restart]').onclick();await turn();assert.deepEqual(calls,[[0,0x86,1]]);ack(new Uint8Array());await request;await done;assert.deepEqual(calls,[[0,0x86,1],'close']);}finally{env.restore();}
});
test('escape during arm drains acknowledgement then cancels without disconnecting',async()=>{
 let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push(p[0]);return p[0]?new Promise(r=>ack=r):new Uint8Array();});env.link.close=()=>assert.fail('must not disconnect');
 try{const done=showRestart(env.link),d=env.body.children[0];const request=d.querySelector('[data-restart]').onclick();d.listeners.cancel({preventDefault(){}});ack(new Uint8Array());await request;await done;assert.deepEqual(calls,[1,0]);}finally{env.restore();}
});
test('lost acknowledgement permits cancellation but never retries arm',async()=>{
 const calls=[],env=fixture(async(c,o,p)=>{calls.push(p[0]);if(p[0])throw Error('Timed out');return new Uint8Array();});
 try{const done=showRestart(env.link),d=env.body.children[0];await d.querySelector('[data-restart]').onclick();assert.match(d.querySelector('[data-status]').textContent,/not confirmed/);await d.querySelector('[data-restart]').onclick();d.querySelector('[data-close]').onclick();await done;assert.deepEqual(calls,[1,0]);}finally{env.restore();}
});
test('lost connection leaves an uncertain outcome but permits dismissing dialog',async()=>{
 const env=fixture(async()=>{env.link.connected=false;throw Error('Connection lost');});
 try{const done=showRestart(env.link),d=env.body.children[0];await d.querySelector('[data-restart]').onclick();assert.match(d.querySelector('[data-status]').textContent,/not confirmed/);d.querySelector('[data-close]').onclick();await done;assert.ok(d.removed);}finally{env.restore();}
});

test('deep sleep hands off only after acknowledgement and explains native guards',async()=>{
 let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push([c,o,...p]);return new Promise(r=>ack=r);});
 env.link.close=async()=>{calls.push('close');env.link.connected=false;};
 try{
  const done=showDeepSleep(env.link),d=env.body.children[0];assert.match(d.innerHTML,/native deep sleep screen/);assert.match(d.innerHTML,/Unplug USB/);
  const pending=d.querySelector('[data-restart]').onclick();await turn();assert.deepEqual(calls,[[0,0x86,2]]);
  ack(new Uint8Array());await pending;await done;assert.deepEqual(calls,[[0,0x86,2],'close']);
 }finally{env.restore();}
});
test('deep sleep cancel while arming drains and disarms without closing transport',async()=>{
 let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push(p[0]);return p[0]?new Promise(r=>ack=r):new Uint8Array();});env.link.close=()=>assert.fail('must not disconnect');
 try{const done=showDeepSleep(env.link),d=env.body.children[0];const pending=d.querySelector('[data-restart]').onclick();d.listeners.cancel({preventDefault(){}});ack(new Uint8Array());await pending;await done;assert.deepEqual(calls,[2,0]);}finally{env.restore();}
});

test('power off requires acknowledgement before disconnecting and explains USB behavior',async()=>{
 let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push([c,o,...p]);return new Promise(r=>ack=r);});
 env.link.close=async()=>{calls.push('close');env.link.connected=false;};
 try{const done=showPowerOff(env.link),d=env.body.children[0];assert.match(d.innerHTML,/unmounts the microSD/);assert.match(d.innerHTML,/external USB power/);const pending=d.querySelector('[data-restart]').onclick();await turn();assert.deepEqual(calls,[[0,0x86,3]]);ack(new Uint8Array());await pending;await done;assert.deepEqual(calls,[[0,0x86,3],'close']);}finally{env.restore();}
});
test('power off Escape cancels an in-flight arm without disconnecting',async()=>{
 let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push(p[0]);return p[0]?new Promise(r=>ack=r):new Uint8Array();});env.link.close=()=>assert.fail('must not disconnect');
 try{const done=showPowerOff(env.link),d=env.body.children[0];const pending=d.querySelector('[data-restart]').onclick();d.listeners.cancel({preventDefault(){}});ack(new Uint8Array());await pending;await done;assert.deepEqual(calls,[3,0]);}finally{env.restore();}
});

for(const [action,id] of [['sync',4],['reboot',5],['download',6],['console',7],['update',8]]){
 test(`C5 ${action} waits for acknowledgement before closing the C5 transport`,async()=>{
  let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push([c,o,...p]);return new Promise(r=>ack=r);});
  env.link.close=async()=>{calls.push('close');env.link.connected=false;};
  try{const done=showC5Maintenance(env.link,action),d=env.body.children[0];const request=d.querySelector('[data-restart]').onclick();await turn();assert.deepEqual(calls,[[0,0x86,id]]);ack(new Uint8Array());await request;await done;assert.deepEqual(calls,[[0,0x86,id],'close']);}finally{env.restore();}
 });
 test(`C5 ${action} cancels an in-flight arm without disconnecting`,async()=>{
  let ack;const calls=[],env=fixture(async(c,o,p)=>{calls.push(p[0]);return p[0]?new Promise(r=>ack=r):new Uint8Array();});env.link.close=()=>assert.fail('must not disconnect');
  try{const done=showC5Maintenance(env.link,action),d=env.body.children[0];const request=d.querySelector('[data-restart]').onclick();d.listeners.cancel({preventDefault(){}});ack(new Uint8Array());await request;await done;assert.deepEqual(calls,[id,0]);}finally{env.restore();}
 });
}
test('unknown C5 maintenance action is rejected before opening a dialog',async()=>{
 await assert.rejects(showC5Maintenance({},'invalid'),/Unknown/);
});
