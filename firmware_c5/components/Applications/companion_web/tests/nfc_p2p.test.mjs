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
import {NfcP2pSession,p2pStatus} from '../src/nfc_p2p.mjs';
const frame=()=>{const b=new Uint8Array(20);b[0]=7;b[4]=1;b[5]=1;b[6]=4;b[12]=128;b[14]=9;b[16]=20;return b;};
test('P2P status validates wire contract and exposes transfer details',()=>{
 const s=p2pStatus(frame(),7);assert.equal(s.miu,128);assert.equal(s.attempts,9);assert.equal(s.length,20);assert.equal(s.label,'Sending NDEF');
 assert.throws(()=>p2pStatus(frame(),8));assert.throws(()=>p2pStatus(new Uint8Array(19),7));
 for(const [offset,value] of [[4,2],[5,2],[6,8],[7,2],[19,1]]){const b=frame();b[offset]=value;assert.throws(()=>p2pStatus(b,7));}
});
test('P2P closes only after pending start and radio cleanup',async()=>{
 let finish,stops=0;const calls=[];
 const link={connected:true,command:async(c,op,p)=>{assert.equal(c,0x12);calls.push(op);if(op===0x50){assert.deepEqual([...p],[1]);return new Promise(resolve=>finish=resolve);}assert.deepEqual([...p],[7,0,0,0]);return Uint8Array.of(stops++===0?1:0);}};
 const session=new NfcP2pSession(link),start=session.start(1);await Promise.resolve();const close=session.close({wait:async()=>{}});finish(Uint8Array.of(7,0,0,0));await start;await close;
 assert.deepEqual(calls,[0x50,0x52,0x52]);assert.equal(session.attempted,false);await assert.rejects(session.status());
});
test('P2P malformed start retires companion, invalid payload never reaches device',async()=>{
 let calls=0,closed=0;const session=new NfcP2pSession({connected:true,command:async()=>{calls++;return new Uint8Array();},close:async()=>closed++});
 await assert.rejects(session.start(2));assert.equal(calls,0);await assert.rejects(session.start(0));await session.close();assert.equal(closed,1);
});
test('P2P failed cleanup remains retryable without restarting transfer',async()=>{
 let reply=2;const session=new NfcP2pSession({connected:true,command:async(c,op)=>op===0x50?Uint8Array.of(7,0,0,0):Uint8Array.of(reply)});
 await session.start(0);await assert.rejects(session.close());assert.equal(session.attempted,true);await assert.rejects(session.start(0));reply=0;await session.close();assert.equal(session.attempted,false);
});

test('P2P disconnect retires a late start even after transport reconnects',async()=>{
 let resolve;const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;return await new Promise(done=>resolve=done);};
 const session=new NfcP2pSession(link),pending=session.start(0);await Promise.resolve();
 link.dispatchEvent(new Event('disconnected'));link.connected=true;
 resolve(Uint8Array.of(7,0,0,0));await assert.rejects(pending,/connection ended/);
 await session.close();assert.equal(session.ticket,0);assert.equal(calls,1);session.dispose();
});
test('P2P cleanup retries never reach a replacement connection',async()=>{
 let calls=0;const link=new EventTarget();link.connected=true;
 link.command=async(c,op)=>{calls++;return op===0x50?Uint8Array.of(7,0,0,0):Uint8Array.of(1);};
 const session=new NfcP2pSession(link);await session.start(0);
 await assert.rejects(session.close({wait:async()=>link.dispatchEvent(new Event('disconnected'))}),/connection ended/);
 assert.equal(calls,2);session.dispose();
});
test('P2P dialog drains pending start and closes on disconnect without stopping a new connection',async()=>{
 const previous=globalThis.document;
 class Element{
  constructor(){this.nodes=new Map();this.listeners={};this.value='0';}
  querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
  addEventListener(key,fn){this.listeners[key]=fn;}
  showModal(){this.open=true;}
  close(){if(this.open){this.open=false;this.listeners.close?.();}}
  remove(){this.removed=true;}
 }
 let dialog,resolve;const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;return await new Promise(done=>resolve=done);};
 globalThis.document={createElement:()=>dialog=new Element(),body:{append(){}}};
 try{
  const {showNfcP2p}=await import('../src/nfc_p2p.mjs');const done=showNfcP2p(link);
  const start=dialog.querySelector('[data-start]').onclick();await Promise.resolve();
  link.dispatchEvent(new Event('disconnected'));assert.equal(dialog.open,true);
  assert.equal(dialog.querySelector('[data-start]').disabled,true);
  resolve(Uint8Array.of(7,0,0,0));await start;await done;
  assert.equal(dialog.removed,true);assert.equal(calls,1);
 }finally{globalThis.document=previous;}
});
