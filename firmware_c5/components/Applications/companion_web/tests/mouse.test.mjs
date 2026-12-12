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
import {MouseSession,MouseJiggle,mouseReport,parseMouseState} from '../src/mouse.mjs';
const turn=()=>new Promise(resolve=>setImmediate(resolve));
test('mouse wire encodes signed movement and rejects malformed actions',()=>{
 assert.deepEqual([...mouseReport(1,-127,127)],[1,129,127,0]);
 for(const args of [[0,0,0],[1,-128,0],[1,0,128],[2,0,0],[2,8,0],[2,1,1],[3,1,1]])assert.throws(()=>mouseReport(...args));
 for(const data of [new Uint8Array(),Uint8Array.of(4),Uint8Array.of(2,0)])assert.throws(()=>parseMouseState(data));
});
test('mouse close drains a pending start and confirms teardown before returning',async()=>{
 let accept,checks=0;const calls=[];
 const session=new MouseSession({command:async(cat,op)=>{calls.push(op);if(op===0x14)await new Promise(resolve=>accept=resolve);if(op===0x16)return Uint8Array.of(checks++<2?1:0);}},{wait:async()=>{}});
 const starting=session.start(0);await turn();const closing=session.close();await turn();assert.deepEqual(calls,[0x14]);
 accept();await starting;await closing;assert.deepEqual(calls,[0x14,0x16,0x11,0x16,0x16]);
 await assert.rejects(session.input(2,1),/closed/);
});
test('mouse does not stop another script and failed stop remains retryable',async()=>{
 let state=3,fail=true;const calls=[];
 const session=new MouseSession({command:async(cat,op)=>{calls.push(op);if(op===0x16)return Uint8Array.of(state);if(op===0x11){if(fail)throw new Error('timeout');state=0;}}});
 await session.start(0);await session.close();assert.equal(calls.includes(0x11),false);
 const retry=new MouseSession(session.link);state=2;await retry.start(1);await assert.rejects(retry.close(),/timeout/);fail=false;await retry.close();assert.equal(state,0);
});
test('mouse bounds queued inputs and drops unsent input after close',async()=>{
 let accept;const reports=[];
 const session=new MouseSession({command:async(cat,op,data)=>{if(op===0x15){reports.push(data);await new Promise(resolve=>accept=resolve);}if(op===0x16)return Uint8Array.of(0);}});
 await session.start(0);const input=session.input(1,12,0);await turn();await assert.rejects(session.input(2,1),/pending/);
 const closing=session.close();accept();await input;await closing;assert.equal(reports.length,1);
});

test('jiggle makes a bounded closed circle with one acknowledged move at a time',async()=>{
 const reports=[],timers=[];const jiggle=new MouseJiggle({input:async(...args)=>reports.push(args)},{schedule:(callback,ms)=>{assert.equal(ms,70);timers.push(callback);return callback;},cancel:id=>{const index=timers.indexOf(id);if(index>=0)timers.splice(index,1);}});
 jiggle.start();await turn();for(let i=1;i<20;i++){assert.equal(timers.length,1);timers.shift()();await turn();}
 assert.equal(reports.length,20);assert.equal(reports.reduce((sum,row)=>sum+row[1],0),0);assert.equal(reports.reduce((sum,row)=>sum+row[2],0),0);assert(reports.every(row=>row[0]===1&&Math.abs(row[1])<=5&&Math.abs(row[2])<=5));jiggle.stop();assert.equal(timers.length,0);
});
test('jiggle stop/restart drains the previous move and stops after a transport failure',async()=>{
 let finish;const reports=[],errors=[],timers=[];let fail=false;
 const jiggle=new MouseJiggle({input:async(...args)=>{reports.push(args);if(fail)throw Error('link failed');await new Promise(resolve=>finish=resolve);}},{schedule:callback=>{timers.push(callback);return callback;},cancel:()=>{},onError:error=>errors.push(error.message)});
 jiggle.start();await turn();jiggle.stop();jiggle.start();await turn();assert.equal(reports.length,1);finish();await turn();assert.equal(reports.length,2);assert.equal(timers.length,0);finish();await turn();assert.equal(timers.length,1);fail=true;timers.shift()();await turn();assert.equal(jiggle.active,false);assert.deepEqual(errors,['link failed']);assert.equal(timers.length,0);
});

test('keyboard shares bounded HID queue and preserves all modifier bits',async()=>{
 const calls=[];let release;const link={command:async(c,o,p)=>{calls.push([c,o,p]);if(o===0x17)await new Promise(r=>release=r);}};
 const session=new MouseSession(link);await session.start(1);assert.throws(()=>session.key(2,0));assert.throws(()=>session.key(0x74,0));assert.throws(()=>session.key(4,256));
 const pending=session.key(4,0x88);await new Promise(r=>setImmediate(r));await assert.rejects(session.key(5));await assert.rejects(session.input(1,1,0));assert.deepEqual([...calls.at(-1)[2]],[4,0x88]);assert.equal(calls.at(-1)[1],0x17);release();await pending;
});
