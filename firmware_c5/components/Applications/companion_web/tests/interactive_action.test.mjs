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
import {createInteractiveAction} from '../src/interactive_action.mjs';
function fixture(){
 let resolve,occupied=true,pending=new Promise(r=>resolve=r),calls=0,warnings=0;
 const action=createInteractiveAction({background:()=>pending,busy:()=>occupied,run:async work=>{calls++;await work();},notify:()=>warnings++});
 return {action,finish(){occupied=false;resolve();},foreground(){pending=null;},occupy(){occupied=true;},get calls(){return calls;},get warnings(){return warnings;}};
}
test('one click waits for background refresh and runs after it releases ownership',async()=>{
 const f=fixture();let executed=false;const task=f.action(()=>{executed=true;});assert.equal(executed,false);f.finish();await task;assert.equal(executed,true);assert.equal(f.calls,1);assert.equal(f.warnings,0);
});
test('repeated clicks during background wait do not queue duplicate actions',async()=>{
 const f=fixture();const first=f.action(()=>{});await f.action(()=>assert.fail('duplicate'));f.finish();await first;assert.equal(f.calls,1);
});
for(const reason of ['navigation','disconnect','replacement screen'])test('waiting action is discarded after '+reason,async()=>{
 const f=fixture();let current=true;const task=f.action(()=>assert.fail('stale action'),null,()=>current);current=false;f.finish();await task;assert.equal(f.calls,0);assert.equal(f.warnings,0);
});
test('foreground ownership is never queued or taken over',async()=>{
 const f=fixture();f.foreground();await f.action(()=>assert.fail('overlap'));assert.equal(f.warnings,1);assert.equal(f.calls,0);
});
test('another foreground owner winning after refresh is not overwritten',async()=>{
 const f=fixture();const task=f.action(()=>assert.fail('overlap'));f.finish();f.occupy();await task;assert.equal(f.warnings,1);assert.equal(f.calls,0);
});
