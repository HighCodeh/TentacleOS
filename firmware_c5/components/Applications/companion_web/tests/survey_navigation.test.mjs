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
import {readFileSync} from 'node:fs';
import vm from 'node:vm';

const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf('async function pollSurvey(job){');
const end=source.indexOf('async function readBluetoothIdentity(){',start);
assert.ok(start>=0 && end>start);
const implementation=source.slice(start,end);

for(const failure of [false,true])test(`leaving a survey ignores late ${failure?'failure':'result'} without stopping a newer survey`,async()=>{
 let complete;
 const response=new Promise((resolve,reject)=>{complete=failure?reject:resolve;});
 const oldJob={cancelled:false,step:()=>response};
 const nextJob={cancelled:false};
 let disposed=0,scheduled=0,domWrites=0;
 const context=vm.createContext({survey:oldJob,link:{connected:true},busy:false,
   document:{querySelector:()=>null},run:async work=>work(),
   disposeSurvey:()=>{disposed++;},scheduleSurvey:()=>{scheduled++;},
   $:()=>{domWrites++;throw new Error('A retired job touched the page');},
 });
 vm.runInContext(implementation,context);
 const pending=context.pollSurvey(oldJob);
 context.survey=nextJob;
 oldJob.cancelled=true;
 complete(failure?new Error('Disconnected'): {phase:'record',record:new Uint8Array(49),count:1,index:0});
 await pending;
 assert.equal(context.survey,nextJob);
 assert.equal(disposed,0);assert.equal(scheduled,0);assert.equal(domWrites,0);
});
