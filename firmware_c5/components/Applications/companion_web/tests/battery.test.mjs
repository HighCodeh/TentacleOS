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
import {parseBattery,requestCharging} from '../src/battery.mjs';
function packet(){const bytes=new Uint8Array(20),view=new DataView(bytes.buffer);bytes.set([1,31,73]);view.setUint16(4,3900,true);view.setInt16(6,-120,true);view.setUint16(8,500,true);view.setUint16(10,448,true);view.setUint32(12,1000,true);bytes[16]=3;bytes.set(new TextEncoder().encode('Off'),17);return bytes;}
test('battery readings preserve signed current, estimated SoC and separate current limits',()=>{
 assert.deepEqual(parseBattery(packet()),{valid:true,soc:73,estimated:true,requested:true,voltage:3900,current:-120,selected:500,effective:448,age:1000,status:'Off'});
 const data=packet();data[1]=16;data[2]=255;const result=parseBattery(data);assert.equal(result.soc,null);assert.equal(result.voltage,null);assert.equal(result.current,null);
});
test('battery parser rejects invalid versions, lengths, flags and percentages',()=>{
 for(const [offset,value] of [[0,2],[1,32],[2,101],[3,1],[16,64]]){const data=packet();data[offset]=value;assert.throws(()=>parseBattery(data));}
 assert.throws(()=>parseBattery(packet().slice(0,-1)));assert.throws(()=>parseBattery(new Uint8Array(16)));
});

test('charging uses explicit requests and validates acknowledgment without retry',async()=>{
 const calls=[],link={command:async(cat,op,data)=>{calls.push([cat,op,...data]);return data;}};
 await requestCharging(link,true);await requestCharging(link,false);assert.deepEqual(calls,[[0,0x78,1],[0,0x78,0]]);
 await assert.rejects(requestCharging(link,1),/Invalid/);assert.equal(calls.length,2);
 for(const reply of [new Uint8Array(),Uint8Array.of(0),Uint8Array.of(2),Uint8Array.of(1,1)]){
  let count=0;await assert.rejects(requestCharging({command:async()=>{count++;return reply;}},true),/not confirmed/);assert.equal(count,1);
 }
 let count=0;await assert.rejects(requestCharging({command:async()=>{count++;throw Error('Service unavailable');}},false),/Service unavailable/);assert.equal(count,1);
});

const {readFileSync}=await import('node:fs');
const {default:vm}=await import('node:vm');
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf('async function readBattery(){'),end=source.indexOf('function renderBadUSB()',start);
assert.ok(start>=0&&end>start);
function screenFixture(){
 const element=()=>({children:[],append(...nodes){this.children.push(...nodes);},replaceChildren(...nodes){this.children=nodes;}});
 const list=element(),nodes=new Map([['#battery-details',list],['#charge-enable',{}],['#charge-pause',{}]]);
 let resolve,reject;
 const context=vm.createContext({$:id=>nodes.get(id),parseBattery,document:{createElement:element},
  link:{connected:true,command:()=>new Promise((yes,no)=>{resolve=yes;reject=no;})}});
 vm.runInContext(source.slice(start,end),context);
 return {context,list,nodes,resolve:value=>resolve(value),reject:error=>reject(error)};
}
test('battery screen disables requests and replaces old telemetry on read failure',async()=>{
 const f=screenFixture();f.list.children=['old reading'];
 const pending=f.context.readBattery();
 assert.equal(f.nodes.get('#charge-enable').disabled,true);
 assert.equal(f.nodes.get('#charge-pause').disabled,true);
 f.reject(Error('timeout'));await assert.rejects(pending,/timeout/);
 assert.match(f.list.children[0].children[1].textContent,/unavailable: timeout/);
});
for(const change of ['replacement','disconnect'])test('battery screen ignores a late reply after '+change,async()=>{
 const f=screenFixture(),pending=f.context.readBattery();
 if(change==='replacement')f.nodes.set('#battery-details',{replaceChildren(){throw Error('Retired query updated new screen');}});
 else f.context.link.connected=false;
 f.resolve(packet());await pending;assert.equal(f.list.children.length,0);
 assert.equal(f.nodes.get('#charge-enable').disabled,true);
 assert.equal(f.nodes.get('#charge-pause').disabled,true);
});
test('battery screen renders current telemetry and enables only the applicable request',async()=>{
 const f=screenFixture(),pending=f.context.readBattery();f.resolve(packet());await pending;
 assert.equal(f.list.children.length,8);
 assert.equal(f.nodes.get('#charge-enable').disabled,true);
 assert.equal(f.nodes.get('#charge-pause').disabled,false);
 assert.equal(f.list.children[4].children[1].textContent,'-120 mA');
});
