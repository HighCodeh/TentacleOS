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
import {BleDetectorSession,parseDetectorRecord} from '../src/ble_detector.mjs';
import {showBleDetector} from '../src/ble_detector_dialog.mjs';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function record(kind=0,index=0,count=1){const data=new Uint8Array(index<count?97:10);data.set([1,kind,1,count,index,Number(index<count),9,0,0,0]);if(data.length===97){data.set([1,2,3,4,5,6,1,200],10);new DataView(data.buffer).setUint32(18,1234,true);data[22]=1;data.set(new TextEncoder().encode('Device'),23);}return data;}
test('detector wire validates session, kind, bounds and record presence',()=>{
 const data=record(),parsed=parseDetectorRecord(data,0,9,0);assert.equal(parsed.record.address,'06:05:04:03:02:01');assert.equal(parsed.record.rssi,-56);assert.equal(parsed.record.ageMs,1234);assert.equal(parsed.record.name,'Device');
 for(const [offset,value] of [[0,2],[1,1],[2,2],[3,51],[4,1],[5,0],[6,10],[16,4]]){const bad=data.slice();bad[offset]=value;assert.throws(()=>parseDetectorRecord(bad,0,9,0));}
 assert.throws(()=>parseDetectorRecord(data.slice(0,96),0,9,0));assert.equal(parseDetectorRecord(record(1,0,0),1,9,0).record,null);
});
test('detectors start correct native operations and replace bounded pages',async()=>{
 for(const kind of [0,1]){const calls=[];let count=2;const session=new BleDetectorSession({connected:true,command:async(c,o,p)=>{calls.push(o);if(o===0x65||o===0x64)return Uint8Array.of(9,0,0,0);if(o===0xf0)return Uint8Array.of(1);if(o===0x7c){const data=record(kind,p[5],count);if(data.length===97)data[10]+=p[5];return data;}return new Uint8Array();}},kind);
 await session.start();await session.read();assert.equal(calls[0],kind===0?0x65:0x64);assert.equal(session.rows.length,2);count=0;await session.read();assert.equal(session.rows.length,0);await session.stop();assert.equal(session.used,false);}
});
test('close interrupts paged reads and drains stop after the outstanding response',async()=>{
 let release;const calls=[];const session=new BleDetectorSession({connected:true,command:async(c,o,p)=>{calls.push(o);if(o===0x65)return Uint8Array.of(9,0,0,0);if(o===0xf0)return Uint8Array.of(1);if(o===0x7c)return new Promise(resolve=>release=resolve);assert.equal(new DataView(p.buffer).getUint32(0,true),9);return new Uint8Array();}},0);
 await session.start();const reading=session.read();await turn();const stopping=session.stop();await turn();assert.equal(calls.at(-1),0x7c);release(record(0,0,50));await reading;await stopping;assert.deepEqual(calls,[0x65,0xf0,0x7c,0xf2]);assert.equal(session.rows.length,0);
});
test('failed start remains stoppable and stale reads preserve last successful results',async()=>{
 let startFails=true;const session=new BleDetectorSession({connected:true,command:async(c,o,p)=>{if(o===0x65){if(startFails)throw Error('timeout');return Uint8Array.of(9,0,0,0);}assert.equal(new DataView(p.buffer).getUint32(0,true),0);return new Uint8Array();}},0);
 await assert.rejects(session.start());assert.equal(session.used,true);await session.stop();assert.equal(session.used,false);
 const stale=new BleDetectorSession({connected:true,command:async(c,o)=>o===0x65?Uint8Array.of(9,0,0,0):o===0xf0?Uint8Array.of(1):record(1)},0);await stale.start();stale.rows=[{name:'retained'}];await assert.rejects(stale.read());assert.equal(stale.rows[0].name,'retained');
});

test('large detector lists renew the lease during traversal',async()=>{
 let heartbeats=0;const session=new BleDetectorSession({connected:true,command:async(c,o,p)=>{if(o===0x65)return Uint8Array.of(9,0,0,0);if(o===0xf0){heartbeats++;return Uint8Array.of(1);}const data=record(0,p[5],50);data[10]=p[5];return data;}},0);
 await session.start();await session.read();assert.equal(session.rows.length,50);assert.equal(heartbeats,7);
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



test('Detector dialog disconnect drains start and never sends offline stop',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 let release;const calls=[];const link=new EventTarget();link.connected=true;link.command=async(c,o)=>{calls.push(o);return new Promise(resolve=>release=resolve);};
 try{let finished=false;const done=showBleDetector(link).then(()=>finished=true),dialog=body.children[0];assert.equal(calls.length,0);
 const start=dialog.querySelector('[data-start]').onclick();await turn();link.connected=false;link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(Uint8Array.of(9,0,0,0));await start;await done;assert.deepEqual(calls,[0x65]);assert.ok(dialog.removed);
 }finally{globalThis.document=old;}
});
