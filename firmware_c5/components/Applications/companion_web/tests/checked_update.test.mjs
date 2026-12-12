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
import {checkedUpdate} from '../src/checked_update.mjs';
for(const stage of ['start','status','wait'])test(`checked update retires its ticket on disconnect during ${stage}`,async()=>{
 const link=new EventTarget(),calls=[];let polls=0,added=0,removed=0;
 const add=link.addEventListener.bind(link),remove=link.removeEventListener.bind(link);
 link.addEventListener=(...args)=>{added++;add(...args);};
 link.removeEventListener=(...args)=>{removed++;remove(...args);};
 const reconnect=()=>{link.dispatchEvent(new Event('disconnected'));link.dispatchEvent(new Event('connected'));};
 link.command=async(_,op)=>{
  calls.push(op);
  if(op===1){if(stage==='start')reconnect();return Uint8Array.of(8,0,0,0);}
  if(stage==='status')reconnect();
  return Uint8Array.of(polls++===0?1:0,0,0,0,0);
 };
 await assert.rejects(checkedUpdate(link,new Uint8Array(),{startOp:1,statusOp:2,label:'Settings',wait:async()=>{if(stage==='wait')reconnect();}}),/connection ended/);
 assert.deepEqual(calls,stage==='start'?[1]:[1,2]);assert.equal(added,1);assert.equal(removed,1);
});
test('checked update releases listener after confirmed success and command failure',async()=>{
 for(const failure of [false,true]){
  let listeners=0;
  const link={addEventListener(){listeners++;},removeEventListener(){listeners--;},command:async(_,op)=>{
   if(failure)throw Error('transport failed');
   return op===1?Uint8Array.of(9,0,0,0):new Uint8Array(5);
  }};
  const job=checkedUpdate(link,new Uint8Array(),{startOp:1,statusOp:2,label:'Settings'});
  if(failure)await assert.rejects(job,/transport failed/);else await job;
  assert.equal(listeners,0);
 }
});
