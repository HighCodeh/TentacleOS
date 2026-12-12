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
import {getEventListeners} from 'node:events';
import assert from 'node:assert/strict';
import {parseWifiMonitor,WifiMonitorSession} from '../src/wifi_monitor.mjs';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
const ack=()=>Uint8Array.of(9,0,0,0);
test('monitor decodes packed native counters, signed RSSI and spectrum bins',()=>{
 const bytes=new Uint8Array(254),view=new DataView(bytes.buffer);view.setUint32(0,99,true);view.setUint32(15,12,true);bytes[51]=6;view.setInt8(52,-65);view.setUint32(53,7,true);view.setInt8(209,-70);
 const padded=new Uint8Array(260);padded.set(bytes,3);const result=parseWifiMonitor(padded.subarray(3,257));
 assert.equal(result.packets,99);assert.equal(result.beacons,12);assert.equal(result.channel,6);assert.equal(result.rssi,-65);assert.deepEqual(result.channels[0],{packets:7,peak:-70});
 assert.throws(()=>parseWifiMonitor(bytes.slice(1)));bytes[13]=2;assert.throws(()=>parseWifiMonitor(bytes));
});
test('monitor requests passive current-channel counters and heartbeats before querying',async()=>{
 const calls=[];const session=new WifiMonitorSession({connected:true,command:async(c,o,p)=>{
 calls.push([c,o,[...p]]);if(o===0x25)return ack();if(o===0xf0)return Uint8Array.of(1);if(o===5)return new Uint8Array(254);return new Uint8Array();}});
 await session.start();await session.read();await session.stop();
 assert.deepEqual(calls,[[1,0x25,[4,0,1,0,1]],[255,240,[9,0,0,0,0,0,0,0]],[0,5,[238,238]],[255,242,[9,0,0,0]]]);
 assert.equal(session.used,false);await assert.rejects(session.start());
});
test('closing during pending start waits then stops the acknowledged session',async()=>{
 let release;const calls=[];const session=new WifiMonitorSession({connected:true,command:async(c,o,p)=>{calls.push([o,[...p]]);if(o===0x25)return new Promise(resolve=>release=resolve);return new Uint8Array();}});
 const start=session.start();await turn();const stop=session.stop();await turn();assert.equal(calls.length,1);release(ack());await start;await stop;assert.deepEqual(calls[1],[0xf2,[9,0,0,0]]);
});
test('lost start allows stop recovery and failed stop remains retryable',async()=>{
 let attempts=0;const calls=[];const session=new WifiMonitorSession({connected:true,command:async(c,o,p)=>{calls.push(o);if(o===0x25)throw Error('timeout');if(++attempts===1)throw Error('busy');assert.deepEqual([...p],[0,0,0,0]);return new Uint8Array();}});
 await assert.rejects(session.start());await assert.rejects(session.stop());assert.equal(session.used,true);await session.stop();assert.equal(session.used,false);assert.deepEqual(calls,[0x25,0xf2,0xf2]);
});
test('ending while heartbeat is pending skips the statistics query',async()=>{
 let release;const calls=[];const link={connected:true,command:async(c,o)=>{calls.push(o);if(o===0x25)return ack();if(o===0xf0)return new Promise(resolve=>release=resolve);return new Uint8Array();}};
 const session=new WifiMonitorSession(link);await session.start();const read=session.read();await turn();const stop=session.stop();release(Uint8Array.of(1));assert.equal(await read,null);await stop;assert.deepEqual(calls,[0x25,0xf0,0xf2]);
});
test('lost heartbeat never presents stale capture statistics',async()=>{
 const session=new WifiMonitorSession({connected:true,command:async(c,o)=>{if(o===0x25)return ack();assert.equal(o,0xf0);return Uint8Array.of(0);}});await session.start();await assert.rejects(session.read(),/ended/);
});

import {showWifiMonitor} from '../src/wifi_monitor_dialog.mjs';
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


test('monitor dialog disconnect drains pending start without sending commands offline',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 let release;const calls=[];const link=new EventTarget();link.connected=true;link.command=async(c,o)=>{calls.push(o);return new Promise(resolve=>release=resolve);};
 try{
  let finished=false;const done=showWifiMonitor(link).then(()=>finished=true),dialog=body.children[0];assert.equal(calls.length,0);
  const start=dialog.querySelector('[data-start]').onclick();await turn();link.connected=false;link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);
  release(ack());await start;await done;assert.deepEqual(calls,[0x25]);assert.ok(dialog.removed);
 }finally{globalThis.document=old;}
});


test('recording requests frames while preserving the AP channel',async()=>{
 const session=new WifiMonitorSession({connected:true,command:async(c,o,p)=>{assert.deepEqual([c,o,...p],[1,0x25,4,0,0,0,1]);return ack();}});
 await session.start(true);
});
test('disconnect keeps complete PCAP packets downloadable and close sends nothing offline',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget(),calls=[];link.connected=true;link.command=async(c,o)=>{calls.push(o);if(o===0x25)return ack();if(o===0xf0)return Uint8Array.of(1);return new Uint8Array(254);};
 try{
  const done=showWifiMonitor(link),dialog=body.children[0];dialog.querySelector('[data-record]').checked=true;await dialog.querySelector('[data-start]').onclick();
  const stream=new Event('stream');stream.detail={category:1,op:0x25,payload:Uint8Array.of(201,6,1,0,0,0,1,0,9)};link.dispatchEvent(stream);
  link.connected=false;link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(dialog.open,true);assert.equal(dialog.querySelector('[data-export]').disabled,false);
  assert.match(dialog.querySelector('[data-record-status]').textContent,/1 packets/);assert.match(dialog.querySelector('[data-status]').textContent,/retained/);
  const before=calls.length;await dialog.querySelector('[data-close]').onclick();await done;assert.equal(calls.length,before);
 }finally{globalThis.document=old;}
});

for(const stage of ['start','heartbeat','statistics','stop'])test(`monitor retires ${stage} reply across reconnect`,async()=>{
 const link=new EventTarget(),calls=[];let release;
 link.connected=true;link.command=async(c,o)=>{
  calls.push(o);
  if(o===({start:0x25,heartbeat:0xf0,statistics:5,stop:0xf2})[stage])return new Promise(resolve=>release=resolve);
  return o===0x25?ack():o===0xf0?Uint8Array.of(1):new Uint8Array();
 };
 const session=new WifiMonitorSession(link);
 let pending;
 if(stage==='start')pending=session.start();
 else{await session.start();pending=stage==='stop'?session.stop():session.read();}
 await turn();assert.equal(typeof release,'function');
 link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
 release(stage==='start'?ack():stage==='heartbeat'?Uint8Array.of(1):stage==='statistics'?new Uint8Array(254):new Uint8Array());
 if(stage==='stop')await pending;else await assert.rejects(pending,/ended/);
 const count=calls.length;await session.stop();assert.equal(calls.length,count);
 await assert.rejects(session.start());assert.equal(calls.length,count);
 if(stage==='heartbeat')assert.equal(calls.includes(5),false);
});

test('monitor disconnect before queued start sends nothing to the replacement connection',async()=>{
 const link=new EventTarget();link.connected=true;let calls=0;link.command=async()=>{calls++;return ack();};
 const session=new WifiMonitorSession(link),pending=session.start();link.dispatchEvent(new Event('disconnected'));
 await assert.rejects(pending,/ended/);await session.stop();assert.equal(calls,0);
 assert.equal(getEventListeners(link,'disconnected').length,0);
});
test('monitor retains its disconnect listener only until confirmed cleanup',async()=>{
 const link=new EventTarget();link.connected=true;let stopAttempts=0;
 link.command=async(c,o)=>{if(o===0x25)return ack();if(++stopAttempts===1)throw Error('busy');return new Uint8Array();};
 const session=new WifiMonitorSession(link);assert.equal(getEventListeners(link,'disconnected').length,0);
 await session.start();assert.equal(getEventListeners(link,'disconnected').length,1);
 await assert.rejects(session.stop(),/busy/);assert.equal(getEventListeners(link,'disconnected').length,1);
 await session.stop();assert.equal(getEventListeners(link,'disconnected').length,0);
});
