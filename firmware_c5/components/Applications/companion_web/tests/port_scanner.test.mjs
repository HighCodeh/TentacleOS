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
import {encodePortScan,parsePortScanStatus,parsePortScanResults,PortScanSession,portScanFeedback} from '../src/port_scanner.mjs';
const config={targetMode:1,portMode:1,protocol:2,ping:true,target:'1.2.3.4',ports:'22,53'};
test('scan failure explains prerequisites without claiming nonexistent partial results',()=>{
 const snapshot={state:5,busy:false,error:0x103,stored:0,saved:0};
 assert.match(portScanFeedback(snapshot),/Wi-Fi uplink/);
 assert.match(portScanFeedback(snapshot),/No results were collected/);
 assert.doesNotMatch(portScanFeedback(snapshot),/Earlier results/);
 assert.match(portScanFeedback({...snapshot,stored:1}),/Earlier results/);
 assert.match(portScanFeedback({...snapshot,saved:12}),/Earlier results/);
 assert.doesNotMatch(portScanFeedback({...snapshot,error:0x101}),/Wi-Fi uplink/);
 assert.match(portScanFeedback({...snapshot,error:0,state:4}),/Cancelled before/);
 assert.match(portScanFeedback({...snapshot,error:0,state:4,stored:1}),/Partial results/);
});
function status(busy=false){const data=new Uint8Array(171);data.set([1,busy?1:4,busy?17:0]);return data;}
test('scanner options and snapshots are bounded and preserve UDP uncertainty',()=>{
 assert.deepEqual(Array.from(encodePortScan(config).slice(0,6)),[1,1,2,1,7,5]);
 for(const patch of [{targetMode:5},{protocol:3},{portMode:3},{ping:1},{target:'x'.repeat(48)},{ports:'x'.repeat(192)},{target:'a\0b'}])assert.throws(()=>encodePortScan({...config,...patch}));
 const data=status();assert.equal(parsePortScanStatus(data).state,4);
 for(let size=0;size<data.length;size++)assert.throws(()=>parsePortScanStatus(data.slice(0,size)));
 for(const [offset,value] of [[0,2],[1,6],[2,32],[3,2],[4,9],[5,129]]){const bad=data.slice();bad[offset]=value;assert.throws(()=>parsePortScanStatus(bad));}
 const row=new Uint8Array(89),view=new DataView(row.buffer);row.set([1,0,0,0,1]);row.set(new TextEncoder().encode('1.2.3.4'),5);view.setUint16(21,53,true);row[23]=1;row[24]=1;
 assert.deepEqual(parsePortScanResults(row,0).rows[0],{ip:'1.2.3.4',port:53,protocol:1,state:1,banner:''});
 assert.throws(()=>parsePortScanResults(row,1));row[24]=3;assert.throws(()=>parsePortScanResults(row,0));
});
test('scanner close drains a pending start and retains retry after transport error',async()=>{
 let finish,failStop=true;const calls=[];
 const session=new PortScanSession({command:async(cat,op)=>{assert.equal(cat,1);calls.push(op);if(op===0x70)return new Promise(resolve=>finish=resolve);if(op===0x71&&failStop)throw new Error('Lost acknowledgement');return status();}});
 const start=session.start(config);await Promise.resolve();const closing=session.stop();assert.deepEqual(calls,[0x70]);finish();await start;await assert.rejects(closing,/Lost acknowledgement/);assert.equal(session.started,true);
 failStop=false;await session.stop();assert.deepEqual(calls,[0x70,0x71,0x71,0x72]);assert.equal(session.started,false);
 await assert.rejects(session.start(config),/already active/);
});
test('scanner stop waits for native cleanup and does not resubmit starts',async()=>{
 let polls=0,starts=0,stops=0;
 const session=new PortScanSession({command:async(_,op)=>{if(op===0x70){starts++;return new Uint8Array();}if(op===0x71){stops++;return new Uint8Array();}return status(++polls<3);}});
 await session.start(config);await session.stop({wait:async()=>{}});assert.equal(polls,3);assert.equal(starts,1);assert.equal(stops,1);assert.equal(session.started,false);
});
