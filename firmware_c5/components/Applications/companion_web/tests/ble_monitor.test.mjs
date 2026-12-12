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
import {BleMonitorSession,parseAdvertisement} from '../src/ble_monitor.mjs';
import {showBleDetector} from '../src/ble_detector_dialog.mjs';
import {showBleMonitor} from '../src/ble_monitor_dialog.mjs';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
const ack=()=>Uint8Array.of(9,0,0,0);
test('BLE wire parser respects packed address, signed RSSI and payload length',()=>{
 const bytes=new Uint8Array(40);bytes.set([1,2,3,4,5,6,1,200,2,0xaa,0xff]);
 assert.deepEqual(parseAdvertisement(bytes),{address:'06:05:04:03:02:01',type:'Random',rssi:-56,hex:'AA FF'});
 for(const bad of [bytes.slice(1),new Uint8Array(41)])assert.throws(()=>parseAdvertisement(bad));
 bytes[8]=32;assert.throws(()=>parseAdvertisement(bytes));bytes[8]=0;bytes[6]=4;assert.throws(()=>parseAdvertisement(bytes));
});
test('BLE history is bounded and ignores arrivals after stop',async()=>{
 const calls=[];const session=new BleMonitorSession({connected:true,command:async(c,o,p)=>{calls.push([c,o,p]);return o===0x61?ack():o===0xf0?Uint8Array.of(1):new Uint8Array();}});
 await session.start();for(let i=0;i<200;i++)session.accept(new Uint8Array(40));session.accept(new Uint8Array(3));
 assert.equal(session.received,200);assert.equal(session.rows.length,128);assert.equal(session.invalid,1);
 await session.read();await session.stop();session.accept(new Uint8Array(40));assert.equal(session.received,200);
 assert.deepEqual(calls.map(x=>x.slice(0,2)),[[2,0x61],[255,0xf0],[255,0xf2]]);assert.deepEqual([...calls[2][2]],[9,0,0,0]);
});
test('BLE stop waits for pending start and lost acknowledgement remains recoverable',async()=>{
 let release;const calls=[];const session=new BleMonitorSession({connected:true,command:async(c,o,p)=>{calls.push([o,p]);if(o===0x61)return new Promise(resolve=>release=resolve);return new Uint8Array();}});
 const start=session.start();await turn();const stop=session.stop();await turn();assert.equal(calls.length,1);release(ack());await start;await stop;assert.deepEqual([...calls[1][1]],[9,0,0,0]);
 let attempts=0;const recovery=new BleMonitorSession({connected:true,command:async(c,o,p)=>{if(o===0x61)throw Error('timeout');assert.deepEqual([...p],[0,0,0,0]);if(++attempts===1)throw Error('busy');return new Uint8Array();}});
 await assert.rejects(recovery.start());await assert.rejects(recovery.stop());assert.equal(recovery.used,true);await recovery.stop();assert.equal(recovery.used,false);
});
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



test('BLE dialog disconnect drains start and never sends offline stop',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 let release;const calls=[];const link=new EventTarget();link.connected=true;link.command=async(c,o)=>{calls.push(o);return new Promise(resolve=>release=resolve);};
 try{let finished=false;const done=showBleMonitor(link).then(()=>finished=true),dialog=body.children[0];assert.equal(calls.length,0);
 const start=dialog.querySelector('[data-start]').onclick();await turn();link.connected=false;link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(ack());await start;await done;assert.deepEqual(calls,[0x61]);assert.ok(dialog.removed);
 }finally{globalThis.document=old;}
});

for(const [name,open,startOp] of [
 ['advertisements',link=>showBleMonitor(link),0x61],
 ['exposure',link=>showBleMonitor(link,true),0x61],
 ['detector',link=>showBleDetector(link,0),0x65]
])for(const reconnect of [false,true])for(const fail of [false,true]){
 test(`${name} pending Stop honors disconnect Close (reconnect=${reconnect}, fail=${fail})`,async()=>{
  const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
  const link=new EventTarget();link.connected=true;const calls=[];let completeStop,listeners=0;
  const add=link.addEventListener.bind(link),remove=link.removeEventListener.bind(link),registered=new Set();
  link.addEventListener=(event,fn)=>{registered.add(fn);listeners=registered.size;add(event,fn);};
  link.removeEventListener=(event,fn)=>{registered.delete(fn);listeners=registered.size;remove(event,fn);};
  link.command=async(_,op)=>{calls.push(op);if(op===startOp)return ack();if(op===0xf2)return new Promise((resolve,reject)=>completeStop=()=>fail?reject(Error('lost stop response')):resolve(new Uint8Array()));return Uint8Array.of(1);};
  try{
   let finished=false;const done=open(link).then(()=>{finished=true;}),dialog=body.children[0];
   await dialog.querySelector('[data-start]').onclick();
   const stop=dialog.querySelector('[data-stop]').onclick();await turn();
   assert.ok(completeStop);link.connected=false;link.dispatchEvent(new Event('disconnected'));
   if(reconnect){link.connected=true;link.dispatchEvent(new Event('connected'));}
   assert.equal(finished,false);completeStop();await stop;await done;
   assert.equal(dialog.removed,true);assert.equal(listeners,0);
   assert.equal(calls.filter(op=>op===0xf2).length,1);
  }finally{globalThis.document=old;}
 });
}
