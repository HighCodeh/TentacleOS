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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
for(const stage of [0,1,2])for(const change of ['navigation','replacement','disconnect','reconnect'])test(`developer stops after ${stage} on ${change}`,async()=>{
 const nodes=new Map([['#diag-boot',{}],['#diag-values',{}]]);
 const calls=[];let resolve,rows=0;
 const context=vm.createContext({connectionEpoch:1,diagnosticHistory:{add(){},render(){}},page:'dev',$:id=>nodes.get(id),
  link:{connected:true,command:async(_,op)=>{calls.push(op);return new Promise(done=>resolve=done);}},
  parseDiagnostics:()=>({}),parseBootMap:()=>[],parseLastCrash:()=>({}),
  diagnosticRows:()=>{rows++;}});
 vm.runInContext(source.slice(source.indexOf('async function readDiagnostics(){'),source.indexOf('function renderGpio(){')),context);
 const pending=context.loadDeveloper();
 for(let index=0;index<stage;index++){resolve(new Uint8Array());await new Promise(done=>setImmediate(done));}
 const prior=rows;
 if(change==='reconnect')context.connectionEpoch++;
 if(change==='navigation')context.page='wifi';
 else if(change==='disconnect')context.link.connected=false;
 else if(change==='replacement'){nodes.set('#diag-boot',{});nodes.set('#diag-values',{});}
 resolve(new Uint8Array());await pending;
 assert.equal(calls.length,stage+1);assert.equal(rows,prior);
});

for(const change of ['none','navigation','replacement','disconnect','reconnect','error','stale'])test('developer battery '+change,async()=>{
 let target={},resolve,reject,rows;
 const context=vm.createContext({connectionEpoch:1,page:'dev',$:()=>target,
  link:{connected:true,command:()=>new Promise((yes,no)=>{resolve=yes;reject=no;})},
  parseBattery:()=>({valid:change!=='stale',status:'Charging',soc:50,estimated:true,voltage:3800,current:100,age:2000}),
  diagnosticRows:(_,value)=>{rows=value;}});
 vm.runInContext(source.slice(source.indexOf('async function readDeveloperBattery(){'),source.indexOf('function renderGpio(){')),context);
 const pending=context.readDeveloperBattery();
 if(change==='reconnect')context.connectionEpoch++;
 if(change==='navigation')context.page='wifi';
 if(change==='replacement')target={};
 if(change==='disconnect')context.link.connected=false;
 if(change==='error')reject(Error('timeout'));else resolve(new Uint8Array());
 await pending;
 if(['navigation','replacement','disconnect','reconnect'].includes(change))assert.equal(rows,undefined);
 else if(change==='error')assert.match(rows[0][1],/unavailable: timeout/);
 else if(change==='stale'){assert.equal(rows[1][1],'Unknown');assert.equal(rows[2][1],'Unavailable');}
 else{assert.equal(rows[1][1],'50% · voltage estimate');assert.equal(rows[2][1],'3.800 V');assert.equal(rows[4][1],'2.0 s');}
});

for(const stage of [0,1,2])test(`retired diagnostic failure at stage ${stage} does not report into the new session`,async()=>{
 const nodes=new Map([['#diag-boot',{}],['#diag-values',{}]]);let resolve,reject,calls=0;
 const context=vm.createContext({connectionEpoch:1,page:'dev',$:id=>nodes.get(id),diagnosticHistory:{add(){},render(){}},
  link:{connected:true,command:()=>{calls++;return new Promise((yes,no)=>{resolve=yes;reject=no;});}},
  parseDiagnostics:()=>({}),parseBootMap:()=>[],diagnosticRows:()=>{}});
 vm.runInContext(source.slice(source.indexOf('async function readDiagnostics(){'),source.indexOf('function renderGpio(){')),context);
 const pending=context.loadDeveloper();
 for(let index=0;index<stage;index++){resolve(new Uint8Array());await new Promise(done=>setImmediate(done));}
 context.connectionEpoch++;reject(Error('retired timeout'));await pending;assert.equal(calls,stage+1);
});
