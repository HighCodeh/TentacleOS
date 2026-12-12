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
import {showGatt} from '../src/gatt_dialog.mjs';
class Element {
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};}
 append(...items){this.children.push(...items);}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command) {
 const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout};
 const body=new Element(),timers=new Map();let token=0;
 globalThis.document={body,createElement:tag=>new Element(tag)};
 globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};
 globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=command;
 return {body,link,timers,async tick(){const [id,callback]=timers.entries().next().value;timers.delete(id);callback();await turn();},restore(){Object.assign(globalThis,old);}};
}
function status(handle=0,value=0){const data=new Uint8Array(72);data.set([3,2,0,0,0,handle,0,handle?1:0,value]);return data;}
function record(index){const data=new Uint8Array(25);data.set([index?2:1,16,index?2:0,1,0,10,0,index?4:0,0,0x19,0x2a]);return data;}
test('GATT modal closes after a pending start and leaves no poll timer',async()=>{
 let accept;const calls=[];const env=fixture(async(cat,op)=>{calls.push(op);if(op===0x66)await new Promise(resolve=>accept=resolve);});
 try{
  const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();
  dialog.querySelector('button').onclick();await turn();assert.deepEqual(calls,[0x66]);assert.equal(dialog.removed,undefined);
  accept();await result;assert.deepEqual(calls,[0x66,0x79]);assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
test('GATT modal keeps failed disconnect visible and retryable',async()=>{
 let failures=1;const env=fixture(async(cat,op)=>{if(op===0x76)return status();if(op===0x77)return record(0);if(op===0x79&&failures--)throw new Error('Bridge timeout');});
 try{
  const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();
  const close=dialog.querySelector('button');close.onclick();await turn();assert.equal(dialog.open,true);assert.equal(close.disabled,false);assert.equal(close.textContent,'Retry disconnect');assert.equal(dialog.querySelector('[role="status"]').textContent,'Bridge timeout');
  close.onclick();await result;assert.equal(dialog.removed,true);
 }finally{env.restore();}
});
test('GATT ignores a status queued before a read instead of displaying stale values',async()=>{
 let pending,hold=false,read=false;
 const env=fixture(async(cat,op,data)=>{
  if(op===0x76){if(hold)return new Promise(resolve=>pending=resolve);return status(read?4:0,0xab);}
  if(op===0x77)return record(data[0]);if(op===0x78)read=true;
 });
 try{
  const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();await env.tick();
  const service=dialog.querySelector('.gatt-records').children[0],row=service.children.at(-1),button=row.children.at(-1);assert.equal(button.textContent,'Read');
  hold=true;await env.tick();button.onclick();await turn();hold=false;pending(status());await turn();
  assert.equal(dialog.querySelector('pre').hidden,true);await env.tick();assert.match(dialog.querySelector('pre').textContent,/0x0004.*1 bytes\nab/);
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await result;assert.equal(env.timers.size,0);
 }finally{env.restore();}
});


test('GATT rejects a mismatched completed read rather than displaying another handle value',async()=>{
 let read=false;const env=fixture(async(_,op,data)=>{if(op===0x76)return status(read?5:0,0xab);if(op===0x77)return record(data[0]);if(op===0x78)read=true;});
 try{
 const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();await env.tick();
 const button=dialog.querySelector('.gatt-records').children[0].children.at(-1).children.at(-1);
 await button.onclick();await env.tick();assert.match(dialog.querySelector('[role="status"]').textContent,/handle changed/);assert.equal(dialog.querySelector('pre').hidden,true);assert.equal(button.disabled,true);
 dialog.querySelector('button').onclick();await result;
 }finally{env.restore();}
});
test('GATT read errors arriving after disconnect do not update the detached dialog',async()=>{
 let reject;const env=fixture(async(_,op,data)=>{if(op===0x76)return status();if(op===0x77)return record(data[0]);if(op===0x78)return new Promise((_,fail)=>reject=fail);});
 try{
 const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();await env.tick();
 const button=dialog.querySelector('.gatt-records').children[0].children.at(-1).children.at(-1);
 const pending=button.onclick();await turn();env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await result;
 const before=dialog.querySelector('[role="status"]').textContent;reject(Error('Late read timeout'));await pending;assert.equal(dialog.querySelector('[role="status"]').textContent,before);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});


test('disconnect during failed GATT cleanup does not revive removed controls',async()=>{
 let reject;const env=fixture(async(_,op)=>{if(op===0x76)return status();if(op===0x77)return record(0);if(op===0x79)return new Promise((_,fail)=>reject=fail);});
 try{const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();const button=dialog.querySelector('button');button.onclick();await turn();env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await result;
 const before=dialog.querySelector('[role="status"]').textContent;reject(Error('Late stop timeout'));await turn();assert.equal(dialog.querySelector('[role="status"]').textContent,before);assert.equal(button.disabled,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});

for(const disconnect of [false,true])test(`GATT record completion after close leaves no timer (disconnect=${disconnect})`,async()=>{
 let accept;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x76)return status();if(op===0x77)return new Promise(resolve=>accept=resolve);});
 try{
  const result=showGatt(env.link,new Uint8Array(172)),dialog=env.body.children[0];await turn();
  assert.equal(typeof accept,'function');
  if(disconnect){env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));}
  else dialog.querySelector('button').onclick();
  accept(record(0));await result;await turn();
  assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
  assert.equal(dialog.querySelector('.gatt-records').children.length,0);
  assert.equal(calls.filter(op=>op===0x79).length,disconnect?0:1);
 }finally{env.restore();}
});
