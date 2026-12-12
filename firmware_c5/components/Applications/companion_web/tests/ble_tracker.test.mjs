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
import {TrackerSession,parseTrackerStatus,trackerPath} from '../src/ble_tracker.mjs';
const target=Uint8Array.of(1,2,3,4,5,6);
function sample(age=100){const b=Uint8Array.of(1,1,1,201,...target,0,0,0,0);new DataView(b.buffer).setUint32(10,age,true);return b;}
test('tracker validates target, framing and freshness without interpreting RSSI as distance',()=>{
 assert.equal(parseTrackerStatus(sample(),target).rssi,-55);assert.equal(parseTrackerStatus(sample(1501),target).fresh,false);
 for(const b of [sample().slice(1),Uint8Array.of(...sample(),0),Uint8Array.of(2,...sample().slice(1))])assert.throws(()=>parseTrackerStatus(b,target));
 const wrong=target.slice();wrong[0]=9;assert.throws(()=>parseTrackerStatus(sample(),wrong));
 const b=sample();b[1]=0;assert.throws(()=>parseTrackerStatus(b));b[2]=0;assert.equal(parseTrackerStatus(b).fresh,false);
});
test('tracker retains stop after lost start acknowledgement and retries failed stop',async()=>{
 const calls=[];let failure=true;const link={connected:true,command:async(c,o)=>{calls.push([c,o]);if(o===0x5c||failure)throw Error('Lost response');return new Uint8Array();}};
 const session=new TrackerSession(link,target);await assert.rejects(session.start());await assert.rejects(session.close());assert.equal(session.owned,true);failure=false;await session.close();assert.equal(session.owned,false);assert.deepEqual(calls,[[2,0x5c],[2,0x5d],[2,0x5d]]);
});
test('close waits for start then prevents queued reads',async()=>{
 let release;const calls=[];const link={connected:true,command:async(c,o)=>{calls.push(o);if(o===0x5c)await new Promise(r=>release=r);return new Uint8Array();}};
 const session=new TrackerSession(link,target),start=session.start();await new Promise(r=>setImmediate(r));const stop=session.close();release();await start;await stop;await assert.rejects(session.status());assert.deepEqual(calls,[0x5c,0x5d]);
});
test('chart preserves missing-reading gaps and bounds RSSI projection',()=>{
 assert.equal(trackerPath([-200,null,100]),'M0.0,100.0 M7.6,0.0');assert.equal(trackerPath([null,NaN]),'');
});

for(const stage of ['start','status','stop'])test(`tracker retires across reconnect during ${stage}`,async()=>{
 const link=new EventTarget(),calls=[];link.connected=true;
 let finish;const selected={start:0x5c,status:0x7b,stop:0x5d}[stage];
 link.command=async(_,op)=>{calls.push(op);if(op===selected)await new Promise(resolve=>finish=resolve);return op===0x7b?sample():new Uint8Array();};
 const session=new TrackerSession(link,target);
 let pending;
 if(stage==='start')pending=session.start();else{await session.start();pending=stage==='status'?session.status():session.close();}
 const outcome=pending.then(()=>null,error=>error);
 await new Promise(resolve=>setImmediate(resolve));
 link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
 finish();const error=await outcome;
 if(stage!=='stop')assert.match(error.message,/connection ended/);else assert.equal(error,null);
 const before=calls.length;await session.close();await session.close();
 assert.equal(calls.length,before);assert.equal(session.owned,false);
 await assert.rejects(session.status(),/closed/);
});
