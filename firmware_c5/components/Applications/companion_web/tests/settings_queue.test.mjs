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
import {SettingsQueue,saveSettings} from '../src/settings_queue.mjs';
function fixture(send=async()=>{}){
 const events=[],jobs=new Map();let id=0,busy=false;
 const queue=new SettingsQueue({send,isBusy:()=>busy,onResult:(...args)=>events.push(args),schedule:fn=>{jobs.set(++id,fn);return id;},cancel:id=>jobs.delete(id)});
 return {queue,events,jobs,setBusy:value=>busy=value,tick:async()=>{const next=jobs.entries().next().value;assert.ok(next);jobs.delete(next[0]);next[1]();await new Promise(resolve=>setImmediate(resolve));}};
}
test('settings wait for telemetry, retain latest section values and copy caller data',async()=>{
 const sent=[],f=fixture(async(section,data)=>sent.push([section,[...data]]));f.setBusy(true);
 const data=Uint8Array.of(10);f.queue.put(0,data);data[0]=99;
 await f.tick();assert.equal(sent.length,0);
 f.queue.put(0,Uint8Array.of(20));f.queue.put(3,Uint8Array.of(50));
 f.setBusy(false);await f.tick();await f.tick();
 assert.deepEqual(sent,[[0,[20]],[3,[50]]]);assert.equal(f.queue.pending.size,0);
 assert.deepEqual(f.events,[[0,null],[3,null]]);
});
test('settings serialize in-flight changes and do not replay after disconnect',async()=>{
 let done;const sent=[],f=fixture((section,data)=>{sent.push([section,[...data]]);return new Promise(resolve=>done=resolve);});
 const data=Uint8Array.of(10);f.queue.put(0,data);data[0]=90;await f.tick();
 f.queue.put(0,Uint8Array.of(20));assert.equal(f.jobs.size,0);assert.deepEqual(sent,[[0,[10]]]);
 f.queue.clear();done();await new Promise(resolve=>setImmediate(resolve));
 assert.equal(f.jobs.size,0);assert.equal(f.events.length,0);assert.equal(f.queue.pending.size,0);
});
test('a rejected write is reported once, without retrying or blocking another section',async()=>{
 const failure=new Error('SD unavailable');const f=fixture(async section=>{if(section===0)throw failure;});
 f.queue.put(0,Uint8Array.of(10));f.queue.put(1,Uint8Array.of(20));await f.tick();await f.tick();
 assert.deepEqual(f.events,[[0,failure],[1,null]]);assert.equal(f.jobs.size,0);
 assert.throws(()=>f.queue.put(8,new Uint8Array()),/section/);
});

test('settings await persistence and propagate SD failures without resubmitting',async()=>{
 const calls=[],ticket=Uint8Array.of(7,0,0,0);let polls=0;
 const link={command:async(cat,op,data)=>{
  calls.push(op);assert.equal(cat,0);
  if(op===0x4d){assert.deepEqual(data,Uint8Array.of(3,70));return ticket;}
  assert.equal(op,0x66);assert.deepEqual(data,ticket);
  return polls++?Uint8Array.of(0,1,1,0,0):Uint8Array.of(1,0,0,0,0);
 }};
 await assert.rejects(saveSettings(link,3,Uint8Array.of(70),{wait:async()=>{}}),/0x101/);
 assert.deepEqual(calls,[0x4d,0x66,0x66]);
});

test('battery saver changes use the native power section and coalesce while busy',async()=>{
 const sent=[],f=fixture(async(section,data)=>sent.push([section,[...data]]));
 f.setBusy(true);f.queue.put(4,Uint8Array.of(0));await f.tick();
 f.queue.put(4,Uint8Array.of(1));f.setBusy(false);await f.tick();
 assert.deepEqual(sent,[[4,[1]]]);assert.deepEqual(f.events,[[4,null]]);
});

test('charge ceiling is queued in its own section and retains the latest target',async()=>{
 const sent=[],f=fixture(async(section,data)=>sent.push([section,[...data]]));f.setBusy(true);
 f.queue.put(6,Uint8Array.of(44,1));f.queue.put(6,Uint8Array.of(132,3));
 f.setBusy(false);await f.queue.flush();assert.deepEqual(sent,[[6,[132,3]]]);
});


test('UI sounds has a separate section and preserves the sound preference wire contract',async()=>{
 const sent=[],f=fixture(async(section,data)=>sent.push([section,[...data]]));
 f.setBusy(true);f.queue.put(7,Uint8Array.of(0));f.queue.put(7,Uint8Array.of(1));
 f.queue.put(1,Uint8Array.of(50,1));f.setBusy(false);
 await f.queue.flush();await f.queue.flush();
 assert.deepEqual(sent,[[7,[1]],[1,[50,1]]]);
 assert.throws(()=>f.queue.put(8,Uint8Array.of(1)),/Invalid/);
});

test('vibration intensity coalesces independently of volume and enabled state',async()=>{
 const sent=[],f=fixture(async(section,data)=>sent.push([section,[...data]]));
 f.setBusy(true);f.queue.put(9,Uint8Array.of(20));f.queue.put(9,Uint8Array.of(80));
 f.queue.put(1,Uint8Array.of(50,0));f.setBusy(false);
 await f.queue.flush();await f.queue.flush();
 assert.deepEqual(sent,[[9,[80]],[1,[50,0]]]);
 assert.throws(()=>f.queue.put(10,Uint8Array.of(1)),/Invalid/);
});

test('section failure remains visible after another success and pending work is explicit',async()=>{
 let fail=true;const f=fixture(async section=>{if(section===0&&fail)throw Error('SD unavailable');});
 f.queue.put(0,Uint8Array.of(10));f.queue.put(1,Uint8Array.of(20));
 await f.tick();assert.match(f.queue.feedback(0,f.events[0][1]),/1 section still pending/);
 await f.tick();const feedback=f.queue.feedback(1,null);
 assert.match(feedback,/Sound & haptics applied and saved/);assert.match(feedback,/Not confirmed: Interface.*SD unavailable/);
 assert.doesNotMatch(feedback,/Settings applied and saved/);
 fail=false;f.queue.put(0,Uint8Array.of(30));await f.tick();assert.equal(f.queue.failures.size,0);
 f.queue.clear();assert.equal(f.queue.feedback(),'No pending settings changes.');
});
