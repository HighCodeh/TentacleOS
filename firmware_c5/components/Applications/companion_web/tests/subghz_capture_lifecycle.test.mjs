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
import {formatSignalRows} from '../src/signal_info.mjs';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf('async function inspectCapture(sequence){');
const end=source.indexOf('const playerSequence=',start);
assert.ok(start>=0&&end>start);
function fixture(){
 const nodes=[],events=[];
 const element=()=>({children:[],setAttribute(){},append(...items){this.children.push(...items);},replaceChildren(){this.children=[];},disabled:false});
 const detail=element();let current=detail;
 const context=vm.createContext({formatSignalRows,Uint8Array,DataView,Date,setTimeout,connectionEpoch:1,page:'subghz',link:{connected:true,command:async()=>new TextEncoder().encode('Protocol: Princeton')},$:()=>current,document:{createElement:()=>{const node=element();nodes.push(node);return node;}},decode:data=>new TextDecoder().decode(data),encode:text=>new TextEncoder().encode(text),concat:(a,b)=>new Uint8Array([...a,...b]),requestText:async()=> 'capture',run:fn=>fn(),record:text=>events.push(text),notify:()=>{}});
 vm.runInContext(source.slice(start,end),context);
 return {context,detail,nodes,events,replace:()=>{current=element();}};
}
test('late capture details cannot populate a replaced page or disconnected session',async()=>{
 for(const kind of ['replace','disconnect','page']){
  const f=fixture();let resolve;f.context.link.command=()=>new Promise(r=>resolve=r);
  const pending=f.context.inspectCapture(1);
  if(kind==='replace')f.replace();else if(kind==='disconnect')f.context.link.connected=false;else f.context.page='wifi';
  resolve(new TextEncoder().encode('Protocol: Princeton'));await pending;
  assert.equal(f.detail.children.length,0);
 }
});
test('retired capture save button cannot submit a mutation',async()=>{
 const f=fixture();await f.context.inspectCapture(1);const save=f.nodes.at(-1);let calls=0;
 f.context.link.command=async()=>{calls++;};f.replace();save.onclick();assert.equal(calls,0);
});
test('disconnect during save acknowledgement does not poll or announce success',async()=>{
 const f=fixture();await f.context.inspectCapture(1);const save=f.nodes.at(-1);const calls=[];let resolve,pending;
 f.context.run=fn=>{pending=fn();};f.context.link.command=async(cat,op)=>{calls.push(op);return new Promise(r=>resolve=r);};
 save.onclick();await new Promise(setImmediate);f.context.link.connected=false;resolve(new Uint8Array());await pending;
 assert.deepEqual(calls,[0x0c]);assert.deepEqual(f.events,[]);assert.equal(save.disabled,false);
});
test('successful current capture save polls once and reports checked completion',async()=>{
 const f=fixture();await f.context.inspectCapture(1);const save=f.nodes.at(-1);const calls=[];let pending;
 f.context.run=fn=>{pending=fn();};f.context.link.command=async(cat,op)=>{calls.push(op);return op===0x0d?Uint8Array.of(1,0,0,0,0):new Uint8Array();};
 save.onclick();await pending;assert.deepEqual(calls,[0x0c,0x0d]);assert.deepEqual(f.events,['Saved capture.sub']);
});

test('new capture selection retires earlier details on the same panel',async()=>{
 const f=fixture();const replies=[];f.context.link.command=()=>new Promise(resolve=>replies.push(resolve));
 const old=f.context.inspectCapture(1),current=f.context.inspectCapture(2);
 replies[1](new TextEncoder().encode('Protocol: Current'));await current;
 const children=[...f.detail.children];
 replies[0](new TextEncoder().encode('Protocol: Old'));await old;
 assert.deepEqual(f.detail.children,children);
});
test('reconnect retires capture details even if panel is retained',async()=>{
 const f=fixture();let resolve;f.context.link.command=()=>new Promise(done=>resolve=done);
 const pending=f.context.inspectCapture(1);f.context.connectionEpoch++;
 resolve(new TextEncoder().encode('Protocol: Old'));await pending;
 assert.equal(f.detail.children.length,0);
});
test('reselecting a capture retires old save controls',async()=>{
 const f=fixture();await f.context.inspectCapture(1);const old=f.nodes.at(-1);
 await f.context.inspectCapture(2);let calls=0;f.context.link.command=async()=>calls++;
 old.onclick();assert.equal(calls,0);
});
test('invalid save completion flag cannot report a saved capture',async()=>{
 const f=fixture();await f.context.inspectCapture(1);const save=f.nodes.at(-1);let pending;
 f.context.run=fn=>pending=fn();f.context.link.command=async(cat,op)=>op===0x0d?Uint8Array.of(2,0,0,0,0):new Uint8Array();
 save.onclick();await assert.rejects(pending,/Invalid save status/);assert.deepEqual(f.events,[]);assert.equal(save.disabled,false);
 assert.equal(f.detail.children.at(-2).textContent,'Invalid save status.');
});

for(const retirement of ['page','reconnect','replacement','disconnect'])test(`capture name decision retired by ${retirement}`,async()=>{
 const f=fixture();await f.context.inspectCapture(1);const save=f.nodes.at(-1);let pending,release,calls=0;
 f.context.requestText=()=>new Promise(resolve=>release=resolve);f.context.run=fn=>pending=fn();f.context.link.command=async()=>{calls++;};
 save.onclick();assert.equal(typeof release,'function');
 if(retirement==='page')f.context.page='wifi';
 if(retirement==='reconnect')f.context.connectionEpoch++;
 if(retirement==='replacement')f.replace();
 if(retirement==='disconnect')f.context.link.connected=false;
 release('capture');await pending;assert.equal(calls,0);assert.deepEqual(f.events,[]);
});
