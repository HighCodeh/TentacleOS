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
import {StorageSummary} from '../src/storage_summary.mjs';
function snapshot({mounted=true,error=0,total=1024n**4n,used=1024n**3n}={}){
 const b=new Uint8Array(58),v=new DataView(b.buffer);b[0]=1;b[1]=Number(mounted);
 v.setInt32(2,error,true);v.setBigUint64(6,total,true);v.setBigUint64(14,used,true);
 b.set(new TextEncoder().encode('exFAT'),46);return b;
}
test('dashboard storage queries actual capacity, including terabyte cards',async()=>{
 const calls=[],link={connected:true,command:async(...args)=>{calls.push(args);return snapshot();}};
 const model=new StorageSummary(link);assert.equal(model.value.percent,null);
 await model.refresh();assert.deepEqual(calls,[[0,0x74]]);assert.equal(model.value.detail,'1.00 / 1024.00 GiB · exFAT');assert.equal(model.value.percent,100/1024);
});
test('missing card and failed query erase previous capacity without claiming an empty card',async()=>{
 let response=snapshot();const link={connected:true,command:async()=>{if(response instanceof Error)throw response;return response;}};
 const model=new StorageSummary(link);await model.refresh();
 response=snapshot({mounted:false,total:0n,used:0n});await model.refresh();assert.equal(model.value.label,'Not mounted');assert.equal(model.value.percent,null);
 response=snapshot({error:257,total:0n,used:0n});await model.refresh();assert.equal(model.value.label,'Capacity unavailable');assert.equal(model.value.percent,null);
 response=new Error('Device is busy');await model.refresh();assert.equal(model.value.label,'Storage unavailable');assert.equal(model.value.detail,'Device is busy');
 response=new Uint8Array(2);await model.refresh();assert.equal(model.value.percent,null);assert.match(model.value.detail,/Invalid/);
 response=snapshot();await model.refresh();assert.notEqual(model.value.percent,null);
});
test('disconnect and new session reject the old pending snapshot',async()=>{
 let release;const link={connected:true,command:()=>new Promise(resolve=>release=resolve)};
 const model=new StorageSummary(link);let updates=0;model.changed=()=>updates++;
 const pending=model.refresh();link.connected=false;model.reset();link.connected=true;
 release(snapshot());await pending;assert.equal(model.value.label,'Not checked');assert.equal(updates,1);
 const pending2=model.refresh();link.connected=false;release(snapshot());await pending2;assert.equal(updates,1);
});
