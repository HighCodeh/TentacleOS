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
import {acBrands,acModes,acFans,encodeAcState} from '../src/ir_ac.mjs';
const state={brand:1,power:true,mode:1,temperature:25,fan:0};
test('AC encoder preserves native state fields and validates brand limits',()=>{
 assert.deepEqual([...encodeAcState(state)],[1,1,1,25,0]);
 for(const brand of [1,4,5])assert.throws(()=>encodeAcState({...state,brand,temperature:16}));
 for(const brand of [2,3,6])assert.equal(encodeAcState({...state,brand,temperature:16})[3],16);
 assert.throws(()=>encodeAcState({...state,brand:2,mode:0,temperature:24}),/25/);
 assert.throws(()=>encodeAcState({...state,brand:2,mode:2,fan:0}),/Low/);
 assert.equal(encodeAcState({...state,brand:2,mode:2,fan:1})[4],1);
 assert.equal(encodeAcState({...state,power:false,temperature:0})[1],0);
 for(const bad of [{brand:7},{mode:5},{fan:4},{power:1},{temperature:25.5},{temperature:256},{temperature:NaN}])assert.throws(()=>encodeAcState({...state,...bad}));
});
test('AC browser catalog follows native protocol order',()=>{
 const native=readFileSync(new URL('../../../../../firmware_p4/components/Service/ir/include/ir_ac.h',import.meta.url),'utf8');
 const names=[...native.matchAll(/^  IR_AC_PROTO_([A-Z]+),/gm)].map(match=>match[1]).filter(name=>name!=='COUNT');
 assert.deepEqual(acBrands,names);assert.equal(acModes.length,5);assert.equal(acFans.length,4);
});
test('actual AC form stops capture, sends one complete state and exposes failure',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const $=key=>{if(!nodes.has(key))nodes.set(key,{});return nodes.get(key);};
 for(const [key,value] of Object.entries({brand:'1',power:'1',mode:'1',temperature:'25',fan:'0'}))$('#ir-ac-'+key).value=value;
 let pending;const calls=[],records=[];let fail=false;
 const context=vm.createContext({$,encodeAcState,Number,page:'infrared',connectionEpoch:1,run:fn=>{pending=fn();},stopRadio:async()=>calls.push('stop'),link:{connected:true,command:async(...args)=>{calls.push(args);if(fail)throw new Error('Cleanup failed');}},record:text=>records.push(text)});
 const first=source.indexOf("  const acForm=");const end=source.indexOf("  document.querySelector('.tool-controls')",first);
 vm.runInContext(source.slice(source.indexOf('async function commandIr('),source.indexOf('function bindInfrared(){')),context);
 vm.runInContext(source.slice(first,end),context);$('#ir-ac-form').onsubmit({preventDefault(){}});await pending;
 assert.equal(calls[0],'stop');assert.deepEqual(calls[1].slice(0,2),[8,0x24]);assert.deepEqual([...calls[1][2]],[1,1,1,25,0]);assert.match($('#ir-ac-status').textContent,/Check the appliance/);
 fail=true;$('#ir-ac-form').onsubmit({preventDefault(){}});await assert.rejects(pending,/Cleanup/);assert.deepEqual(Array.from(context.activeRadio),[8,4]);assert.equal(records.length,1);assert.equal($('#ir-ac-status').textContent,'Cleanup failed');
});

test('all IR transmit paths retain cleanup ownership on error and release after checked Stop',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 for(const op of [1,2,0x22,0x24]){
  const calls=[];let fail=true;
  const context=vm.createContext({activeRadio:null,connectionEpoch:1,page:'infrared',radioResult:()=>{},link:{connected:true,command:async(...args)=>{calls.push(args);if(fail)throw new Error('No acknowledgement');return new Uint8Array();}}});
  vm.runInContext(source.slice(source.indexOf('async function commandIr('),source.indexOf('function bindInfrared(){')),context);
  vm.runInContext(source.slice(source.indexOf('async function stopRadio(){'),source.indexOf('function renderRadioTools(){')),context);
  context.isIrCapturing=true;await assert.rejects(context.commandIr(op,Uint8Array.of(1)),/acknowledgement/);assert.equal(context.isIrCapturing,false);assert.deepEqual(Array.from(context.activeRadio),[8,4]);
  await assert.rejects(context.stopRadio(),/acknowledgement/);assert.deepEqual(Array.from(context.activeRadio),[8,4]);
  fail=false;await context.stopRadio();assert.equal(context.activeRadio,null);
  assert.deepEqual(calls.map(call=>call[1]),[op,4,4]);
  await context.commandIr(op,Uint8Array.of(1));assert.equal(context.activeRadio,null);
 }
});

for(const op of [1,2,0x22,0x24])for(const retirement of ['disconnect','replacement','failed-replacement'])test(`IR send ownership ${op}: ${retirement}`,async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');let resolve,reject;
 const ctx=vm.createContext({activeRadio:null,isIrCapturing:true,link:{command:()=>new Promise((done,fail)=>{resolve=done;reject=fail;})}});
 vm.runInContext(source.slice(source.indexOf('async function commandIr('),source.indexOf('function bindInfrared(){')),ctx);
 const pending=ctx.commandIr(op,Uint8Array.of(1));
 assert.equal(ctx.isIrCapturing,false);assert.deepEqual(Array.from(ctx.activeRadio),[8,4]);
 const replacement=retirement==='disconnect'?null:[9,3];ctx.activeRadio=replacement;
 if(retirement==='failed-replacement'){reject(Error('Old send failed'));await assert.rejects(pending,/Old send failed/);}
 else {resolve(Uint8Array.of(7));assert.deepEqual(await pending,Uint8Array.of(7));}
 assert.equal(ctx.activeRadio,replacement);
});

for(const boundary of ['stop','send','failure'])for(const kind of ['reconnect','navigation','disconnect','replacement'])test(`AC form ${boundary}: ${kind}`,async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map(),records=[];
 const $=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 for(const [key,value] of Object.entries({brand:'1',power:'1',mode:'1',temperature:'25',fan:'0'}))$('#ir-ac-'+key).value=value;
 let pending,release,reject,commands=0;
 const ctx=vm.createContext({$,encodeAcState,Number,page:'infrared',connectionEpoch:1,run:fn=>pending=fn(),record:text=>records.push(text),
 stopRadio:()=>boundary==='stop'?new Promise(resolve=>release=resolve):Promise.resolve(),
 commandIr:()=>{commands++;return new Promise((resolve,fail)=>{release=resolve;reject=fail;});},link:{connected:true}});
 const start=source.indexOf('  const acForm=');
 vm.runInContext(source.slice(start,source.indexOf("  document.querySelector('.tool-controls')",start)),ctx);
 const status=$('#ir-ac-status');$('#ir-ac-form').onsubmit({preventDefault(){}});await new Promise(setImmediate);
 if(kind==='reconnect')ctx.connectionEpoch++;
 if(kind==='navigation')ctx.page='home';
 if(kind==='disconnect')ctx.link.connected=false;
 if(kind==='replacement')nodes.set('#ir-ac-form',{});
 if(boundary==='failure')reject(Error('Old failure'));else release();
 await pending;assert.equal(commands,boundary==='stop'?0:1);assert.equal(records.length,0);assert.equal(status.textContent,'Sending appliance state…');
});
