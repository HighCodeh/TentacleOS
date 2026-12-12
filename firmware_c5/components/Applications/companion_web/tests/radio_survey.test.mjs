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
import {RadioSurvey} from '../src/radio_survey.mjs';
import {parseWifiIdentity} from '../src/radios.mjs';
function transport(responses){return {calls:[],async command(category,op,data){this.calls.push([category,op,data]);assert.ok(responses.length,'unexpected command');return responses.shift();}};}
test('survey yields between polls and every result; completed pass repeats',async()=>{
 const records=[new Uint8Array(49),new Uint8Array(49)],link=transport([new Uint8Array(),Uint8Array.of(1),Uint8Array.of(0),Uint8Array.of(2,0),...records,new Uint8Array()]);
 const job=new RadioSurvey(link);
 assert.equal((await job.step()).phase,'scanning');assert.deepEqual(link.calls[0].slice(0,2),[1,0x2a]);
 assert.equal((await job.step()).phase,'scanning');assert.equal((await job.step()).phase,'reading');assert.equal((await job.step()).count,2);
 for(let i=0;i<2;i++){const before=link.calls.length,event=await job.step();assert.equal(link.calls.length,before+1);assert.equal(event.index,i);assert.equal(event.phase,'record');assert.notEqual(event.record,records[i]);}
 assert.deepEqual(await job.step(),{phase:'complete',count:2,repeat:true});assert.equal((await job.step()).phase,'scanning');
});
test('stop finishes an active pass, and cancels a scheduled pass immediately',async()=>{
 const link=transport([new Uint8Array(),Uint8Array.of(0),Uint8Array.of(0,0)]),job=new RadioSurvey(link);
 await job.step();assert.equal(job.stopAfterPass(),false);await job.step();await job.step();assert.deepEqual(await job.step(),{phase:'complete',count:0,repeat:false});assert.equal((await job.step()).phase,'stopped');
 const scheduled=new RadioSurvey(transport([]));assert.equal(scheduled.stopAfterPass(),true);assert.equal((await scheduled.step()).phase,'stopped');
});
test('navigation discards a pending response and prevents subsequent requests',async()=>{
 let respond;const link={command:()=>new Promise(resolve=>{respond=resolve;})},job=new RadioSurvey(link);
 const pending=job.step();job.dispose();respond(new Uint8Array());assert.equal((await pending).phase,'stopped');assert.equal((await job.step()).phase,'stopped');
});
test('scan errors and impossible counts fail without unbounded allocations',async()=>{
 let now=0;const timeout=new RadioSurvey(transport([new Uint8Array(),Uint8Array.of(1)]),{now:()=>now});await timeout.step();now=45001;await assert.rejects(timeout.step(),/finish in time/);
 for(const response of [Uint8Array.of(1),Uint8Array.of(1,1)]){
 const job=new RadioSurvey(transport([new Uint8Array(),Uint8Array.of(0),response]));await job.step();await job.step();await assert.rejects(job.step());}
 const invalid=new RadioSurvey(transport([new Uint8Array(),Uint8Array.of(2)]));await invalid.step();await assert.rejects(invalid.step(),/status/);
});
test('BLE discovery uses its native duration and does not automatically repeat',async()=>{
 const link=transport([new Uint8Array(),Uint8Array.of(0),Uint8Array.of(1,0),new Uint8Array(172)]),job=new RadioSurvey(link,{wifi:false});
 await job.step();assert.deepEqual(link.calls[0],[2,0x50,Uint8Array.of(0x88,0x13,0,0)]);await job.step();await job.step();await job.step();assert.equal((await job.step()).repeat,false);
});
test('network identity respects network byte order and rejects malformed lengths',()=>{
 const bytes=Uint8Array.of(1,0,1,2,3,4,255,192,168,4,1,255,255,255,0,192,168,4,1);
 assert.deepEqual(parseWifiIdentity(bytes),{interface:1,mac:'00:01:02:03:04:FF',ip:'192.168.4.1',netmask:'255.255.255.0',gateway:'192.168.4.1'});
 for(let i=0;i<bytes.length;i++)assert.throws(()=>parseWifiIdentity(bytes.subarray(0,i)));
 bytes[0]=2;assert.throws(()=>parseWifiIdentity(bytes));
});
