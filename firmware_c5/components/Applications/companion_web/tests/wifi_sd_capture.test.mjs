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
import {parseWifiSdCapture,parseWifiCaptureDetails,parseWifiObservationBssid,showWifiSdCapture} from '../src/wifi_sd_capture.mjs';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function snapshot(state=4,error=0){const b=new Uint8Array(273),v=new DataView(b.buffer);v.setUint32(0,9,true);b[4]=state;v.setInt32(5,error,true);v.setBigUint64(9,1234n,true);b.set(new TextEncoder().encode('/sdcard/wifi/pcap/test.pcap'),17);return b;}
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



test('native capture parser validates packed length, file path and states',()=>{
 assert.deepEqual(parseWifiSdCapture(snapshot()),{ticket:9,state:4,error:0,bytes:1234,path:'/sdcard/wifi/pcap/test.pcap',pending:false});
 assert.equal(parseWifiSdCapture(snapshot(2)).pending,true);assert.throws(()=>parseWifiSdCapture(snapshot().slice(1)));
 const bad=snapshot();bad[4]=6;assert.throws(()=>parseWifiSdCapture(bad));bad[4]=4;bad.fill(65,17);assert.throws(()=>parseWifiSdCapture(bad));
});
test('capture controls start native writer and report confirmed file close errors',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 const link=new EventTarget(),calls=[];link.connected=true;link.command=async(c,o,p)=>{calls.push([c,o,p]);return o===0xb0?Uint8Array.of(9,0,0,0):snapshot(5,0x101);};
 try{const done=showWifiSdCapture(link),d=body.children[0];await d.querySelector('[data-start]').onclick();assert.deepEqual(calls.map(c=>c.slice(0,2)),[[1,0xb0],[1,0xb1]]);assert.match(d.querySelector('[data-status]').textContent,/Capture failed.*101/);assert.match(d.querySelector('[data-path]').textContent,/test.pcap/);d.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=old;}
});
test('close during start waits for ticket and requests stop before releasing dialog',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};let release;
 const link=new EventTarget(),calls=[];link.connected=true;link.command=async(c,o,p)=>{calls.push(o);if(o===0xb0)return new Promise(resolve=>release=resolve);assert.equal(o,0xb2);assert.equal(p.length,0);return snapshot();};
 try{let finished=false;const done=showWifiSdCapture(link).then(()=>finished=true),d=body.children[0];const start=d.querySelector('[data-start]').onclick();await turn();d.querySelector('[data-close]').onclick();assert.equal(finished,false);release(Uint8Array.of(9,0,0,0));await start;await done;assert.deepEqual(calls,[0xb0,0xb2]);}finally{globalThis.document=old;}
});
for(const pending of ['start','status'])test('stop feedback survives delayed '+pending+' reply until file close is confirmed',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 let releasePending,releaseStop,stopSeen;
 const stopped=new Promise(resolve=>stopSeen=resolve),link=new EventTarget();link.connected=true;
 link.command=async(c,o)=>{
  if(o===0xb0)return pending==='start'?new Promise(resolve=>releasePending=resolve):Uint8Array.of(9,0,0,0);
  if(o===0xb1)return new Promise(resolve=>releasePending=resolve);
  assert.equal(o,0xb2);stopSeen();return new Promise(resolve=>releaseStop=resolve);
 };
 try{
  const done=showWifiSdCapture(link),d=body.children[0],start=d.querySelector('[data-start]').onclick();await turn();
  d.querySelector('[data-stop]').onclick();
  assert.match(d.querySelector('[data-status]').textContent,/Stopping capture/);assert.equal(d.querySelector('[data-stop]').disabled,true);
  releasePending(pending==='start'?Uint8Array.of(9,0,0,0):snapshot(2));await stopped;
  assert.match(d.querySelector('[data-status]').textContent,/Stopping capture/);assert.equal(d.querySelector('[data-browse]').disabled,true);
  releaseStop(snapshot(4));await start;
  assert.match(d.querySelector('[data-status]').textContent,/Capture saved/);assert.equal(d.querySelector('[data-browse]').disabled,false);
  d.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=old;}
});
test('disconnect drains pending command and sends no offline status or stop',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};let release;
 const link=new EventTarget(),calls=[];link.connected=true;link.command=async(c,o)=>{calls.push(o);return new Promise(resolve=>release=resolve);};
 try{let finished=false;const done=showWifiSdCapture(link).then(()=>finished=true),d=body.children[0];const start=d.querySelector('[data-start]').onclick();await turn();link.connected=false;link.dispatchEvent(new Event('disconnected'));assert.equal(finished,false);release(Uint8Array.of(9,0,0,0));await start;await done;assert.deepEqual(calls,[0xb0]);}finally{globalThis.document=old;}
});


test('lost start acknowledgement retains the dialog until stop recovery succeeds',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};let stops=0;
 const link=new EventTarget();link.connected=true;link.command=async(c,o,p)=>{if(o===0xb0)throw Error('timeout');assert.equal(o,0xb2);assert.equal(p.length,0);if(++stops===1)throw Error('busy');return snapshot();};
 try{let finished=false;const done=showWifiSdCapture(link).then(()=>finished=true),d=body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-start]').disabled,true);await d.querySelector('[data-close]').onclick();assert.equal(finished,false);assert.match(d.querySelector('[data-status]').textContent,/busy/);await d.querySelector('[data-stop]').onclick();await done;assert.equal(stops,2);}finally{globalThis.document=old;}
});


test('capture filter selection maps to native EAPOL without changing channel',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 const link=new EventTarget();link.connected=true;link.command=async(c,o,p)=>{assert.equal(c,1);if(o===0xb0){assert.deepEqual([...p],[3]);return Uint8Array.of(9,0,0,0);}return snapshot();};
 try{const done=showWifiSdCapture(link),d=body.children[0];d.querySelector('[data-filter]').value='3';await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-filter]').disabled,false);d.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=old;}
});


test('per-AP details decode bounded files and queue-loss counters',()=>{
 const bytes=new Uint8Array(100),v=new DataView(bytes.buffer);v.setUint32(0,9,true);bytes[4]=1;v.setUint32(17,3,true);bytes[25]=0xaa;bytes[31]=1;v.setUint32(32,7,true);bytes.set(new TextEncoder().encode('example.pcap'),36);
 const parsed=parseWifiCaptureDetails(bytes);assert.equal(parsed.dropped,3);assert.deepEqual(parsed.files,[{bssid:'AA:00:00:00:00:00',hasSsid:true,frames:7,filename:'example.pcap'}]);
 assert.throws(()=>parseWifiCaptureDetails(bytes.slice(1)));bytes[31]=2;assert.throws(()=>parseWifiCaptureDetails(bytes));bytes[31]=1;bytes.fill(65,36);assert.throws(()=>parseWifiCaptureDetails(bytes));
});


test('completed per-AP capture displays native filenames as literal text',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 const details=new Uint8Array(100),v=new DataView(details.buffer);v.setUint32(0,9,true);details[4]=1;v.setUint32(17,2,true);details[31]=1;details.set(new TextEncoder().encode('<test>.pcap'),36);
 const link=new EventTarget(),calls=[];link.connected=true;link.command=async(c,o)=>{calls.push(o);if(o===0xb0)return Uint8Array.of(9,0,0,0);return o===0xb3?details:snapshot();};
 try{const done=showWifiSdCapture(link),d=body.children[0];d.querySelector('[data-filter]').value='4';await d.querySelector('[data-start]').onclick();assert.deepEqual(calls,[0xb0,0xb1,0xb3]);assert.match(d.querySelector('[data-queue]').textContent,/2 dropped/);assert.equal(d.querySelector('[data-files]').children[0].children[0].textContent,'<test>.pcap');d.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=old;}
});


test('saved RAW capture opens its real parent folder without a typed path',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 const link=new EventTarget();link.connected=true;link.command=async(c,o)=>o===0xb0?Uint8Array.of(9,0,0,0):snapshot();
 try{const done=showWifiSdCapture(link),d=body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-browse]').disabled,false);d.querySelector('[data-browse]').onclick();assert.equal(await done,'/sdcard/wifi/pcap');}finally{globalThis.document=old;}
});
test('browsing cannot bypass an unresolved capture start or cleanup',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};let release;
 const link=new EventTarget();link.connected=true;link.command=async(c,o)=>o===0xb0?new Promise(resolve=>release=resolve):snapshot();
 try{const done=showWifiSdCapture(link),d=body.children[0];const start=d.querySelector('[data-start]').onclick();d.querySelector('[data-browse]').onclick();assert.equal(d.open,true);release(Uint8Array.of(9,0,0,0));await start;d.querySelector('[data-browse]').onclick();assert.equal(await done,'/sdcard/wifi/pcap');}finally{globalThis.document=old;}
});

for(const mode of ['observed','unavailable','disconnect'])test('passive capture handshake observations '+mode,async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 const link=new EventTarget(),calls=[];link.connected=true;let d;
 link.command=async(c,o,p)=>{
  calls.push([c,o]);
  if(o===0xb0){assert.deepEqual([...p],[3]);return Uint8Array.of(9,0,0,0);}
  if(o===0xb1)return snapshot(2);
  if(o===0xb2)return snapshot(4);
  if(o===0xb3){const b=new Uint8Array(25);b[0]=9;return b;}
  assert.equal(c,0);assert.equal(o,5);assert.deepEqual([...p],[0xee,0xee]);
  if(mode==='disconnect'){link.connected=false;link.dispatchEvent(new Event('disconnected'));}
  else d.querySelector('[data-stop]').onclick();
  if(mode==='unavailable')throw Error('stats timeout');
  const b=new Uint8Array(254);b[13]=1;b[14]=1;b[51]=6;new DataView(b.buffer).setUint32(0,25,true);return b;
 };
 try{
  const done=showWifiSdCapture(link);d=body.children[0];d.querySelector('[data-filter]').value='3';await d.querySelector('[data-start]').onclick();
  if(mode==='observed'){assert.match(d.querySelector('[data-observed]').textContent,/Channel 6.*25 packets.*EAPOL pair: observed.*PMKID: observed/);assert.equal(d.querySelector('[data-eapol-ap]').textContent,'Observed · address not queried');assert.equal(d.querySelector('[data-pmkid-ap]').textContent,'Observed · address not queried');}
  if(mode==='unavailable'){assert.equal(d.querySelector('[data-eapol-ap]').textContent,'Observation unavailable');assert.equal(d.querySelector('[data-pmkid-ap]').textContent,'Observation unavailable');assert.match(d.querySelector('[data-observed]').textContent,/Observations unavailable: stats timeout/);assert.match(d.querySelector('[data-status]').textContent,/Capture saved/);}
  if(mode==='disconnect'){assert.ok(d.removed);assert.equal(calls.filter(([,op])=>op===0xb2).length,0);assert.equal(d.querySelector('[data-observed]').textContent,'No observation received yet.');}
  else d.querySelector('[data-close]').onclick();
  await done;
 }finally{globalThis.document=old;}
});


test('observed AP parser rejects missing, multicast and malformed addresses',()=>{
 assert.equal(parseWifiObservationBssid(Uint8Array.of(2,1,2,3,4,5)),'02:01:02:03:04:05');
 for(const bytes of [new Uint8Array(6),new Uint8Array(5),Uint8Array.of(255,255,255,255,255,255),Uint8Array.of(1,2,3,4,5,6),[2,1,2,3,4,5]])assert.throws(()=>parseWifiObservationBssid(bytes));
});

for(const mode of ['addresses','unavailable','stop','disconnect','new-run'])test('observed AP addresses lifecycle '+mode,async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:t=>new Element(t)};
 const link=new EventTarget(),calls=[];link.connected=true;let d,runs=0;
 link.command=async(c,o,p)=>{
  calls.push([c,o]);
  if(o===0xb0){runs++;return Uint8Array.of(9,0,0,0);}
  if(o===0xb1)return snapshot(runs>1?4:2);
  if(o===0xb2)return snapshot(4);
  if(o===0xb3){const bytes=new Uint8Array(25);bytes[0]=9;return bytes;}
  if(c===0&&o===5){const bytes=new Uint8Array(254);bytes[13]=1;bytes[14]=1;return bytes;}
  assert.equal(c,1);assert.equal(p.length,0);assert.ok(o===0x34||o===0x32);
  if(mode==='disconnect'){link.connected=false;link.dispatchEvent(new Event('disconnected'));}
  if(mode==='stop'||o===0x32)d.querySelector('[data-stop]').onclick();
  if(mode==='unavailable')throw Error('address timeout');
  return Uint8Array.of(2,1,2,3,4,o);
 };
 try{
  const done=showWifiSdCapture(link);d=body.children[0];d.querySelector('[data-filter]').value='3';await d.querySelector('[data-start]').onclick();
  if(mode==='disconnect'){assert.ok(d.removed);assert.equal(calls.filter(([,op])=>op===0x32||op===0xb2).length,0);}
  else{
   if(mode==='unavailable')assert.match(d.querySelector('[data-eapol-ap]').textContent,/Address unavailable: address timeout/);
   else assert.equal(d.querySelector('[data-eapol-ap]').textContent,'02:01:02:03:04:34');
   if(mode==='stop'){assert.equal(calls.filter(([,op])=>op===0x32).length,0);assert.equal(d.querySelector('[data-pmkid-ap]').textContent,'Observed · address not queried');}
   else if(mode!=='unavailable')assert.equal(d.querySelector('[data-pmkid-ap]').textContent,'02:01:02:03:04:32');
   assert.match(d.querySelector('[data-status]').textContent,/Capture saved/);
   if(mode==='new-run'){await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-eapol-ap]').textContent,'Not observed');assert.equal(d.querySelector('[data-pmkid-ap]').textContent,'Not observed');}
   d.querySelector('[data-close]').onclick();
  }
  await done;
 }finally{globalThis.document=old;}
});
