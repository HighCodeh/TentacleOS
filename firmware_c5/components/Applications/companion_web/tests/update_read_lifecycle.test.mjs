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
const start=source.indexOf('async function readUpdate(){');
const code=source.slice(start,source.indexOf('\nrender();',start));
for(const change of ['replacement','navigation','disconnect','reconnect'])test(`OTA status ignores ${change} during a pending read`,async()=>{
 let resolve,calls=0;const old={},fresh={};let title=old;
 const context=vm.createContext({connectionEpoch:0,page:'update',Uint8Array,DataView,decode:()=>'',
  $:id=>{if(id==='#update-title')return title;throw Error('stale response touched controls');},
  link:{connected:true,command:()=>{calls++;return new Promise(done=>resolve=done);}}});
 vm.runInContext(code,context);const pending=context.readUpdate();
 if(change==='replacement')title=fresh;
 if(change==='navigation')context.page='home';
 if(change==='disconnect')context.link.connected=false;
 if(change==='reconnect')context.connectionEpoch++;
 resolve(Uint8Array.of(255));await pending;
 assert.equal(calls,1);assert.deepEqual(old,{});assert.deepEqual(fresh,{});
});
test('OTA status renders a current response',async()=>{
 const nodes=new Map();const node=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 const data=new Uint8Array(13);data[0]=4;data[2]=100;
 const context=vm.createContext({connectionEpoch:0,page:'update',Uint8Array,DataView,decode:()=>'', $:node,
  link:{connected:true,command:async()=>data}});
 vm.runInContext(code,context);await context.readUpdate();
 assert.equal(node('#update-title').textContent,'Ready to install');
 assert.equal(node('#update-install').disabled,false);
 assert.equal(node('#update-download').disabled,true);
});

for(const [label,modify] of [
 ['unknown state',data=>{data[0]=14;}],
 ['unknown flags',data=>{data[1]=8;}],
 ['invalid percentage',data=>{data[2]=101;}],
 ['truncated text',data=>{data[11]=1;}],
 ['oversized version',data=>{data[11]=32;return new Uint8Array([...data,...new Uint8Array(32)]);}],
 ['oversized message',data=>{data[12]=112;return new Uint8Array([...data,...new Uint8Array(112)]);}]
])test(`OTA ${label} cannot leave installation enabled`,async()=>{
 const nodes=new Map();const node=id=>{if(!nodes.has(id))nodes.set(id,{disabled:false});return nodes.get(id);};
 let data=new Uint8Array(13);data[0]=4;data=modify(data)||data;
 const context=vm.createContext({connectionEpoch:0,page:'update',Uint8Array,DataView,decode:()=>'', $:node,
  link:{connected:true,command:async()=>data}});
 vm.runInContext(code,context);
 await assert.rejects(context.readUpdate(),/Invalid updater status/);
 assert.equal(node('#update-install').disabled,true);
 assert.equal(node('#update-download').disabled,true);
 assert.equal(node('#update-title').textContent,'Update status unavailable');
});

test('OTA timeout disables stale install until a successful status read',async()=>{
 const nodes=new Map();const node=id=>{if(!nodes.has(id))nodes.set(id,{disabled:false});return nodes.get(id);};
 let failed=true;const data=new Uint8Array(13);data[0]=4;
 const context=vm.createContext({connectionEpoch:0,page:'update',Uint8Array,DataView,decode:()=>'', $:node,
  link:{connected:true,command:async()=>{if(failed)throw Error('transport timeout');return data;}}});
 vm.runInContext(code,context);
 await assert.rejects(context.readUpdate(),/transport timeout/);
 assert.equal(node('#update-install').disabled,true);
 assert.equal(node('#update-download').disabled,true);
 assert.match(node('#update-message').textContent,/may still be running/);
 failed=false;await context.readUpdate();assert.equal(node('#update-install').disabled,false);
});
for(const change of ['replacement','navigation','reconnect'])test(`OTA timeout after ${change} does not affect the current view`,async()=>{
 const old={},fresh={};let current=old,reject;
 const context=vm.createContext({connectionEpoch:0,page:'update', $:id=>{if(id==='#update-title')return current;throw Error('stale failure touched controls');},
  link:{connected:true,command:()=>new Promise((_,no)=>reject=no)}});
 vm.runInContext(code,context);const pending=context.readUpdate();
 if(change==='replacement')current=fresh;else if(change==='reconnect')context.connectionEpoch++;else context.page='home';
 reject(Error('old transport timeout'));await pending;
 assert.deepEqual(old,{});assert.deepEqual(fresh,{});
});

for(const invalid of [false,true])test(`OTA unknown state locks all mutations and a fresh read restores native availability (${invalid?'malformed':'timeout'})`,async()=>{
 const nodes=new Map();const node=id=>{if(!nodes.has(id))nodes.set(id,{disabled:false});return nodes.get(id);};
 let failed=true;const data=new Uint8Array(13);data[0]=0;
 const context=vm.createContext({connectionEpoch:0,page:'update',Uint8Array,DataView,decode:()=>'', $:node,
  link:{connected:true,command:async()=>{if(failed){if(invalid)return Uint8Array.of(255);throw Error('timeout');}return data;}}});
 vm.runInContext(code,context);await assert.rejects(context.readUpdate());
 for(const id of ['#update-download','#update-install','#update-cancel','#update-form button[type="submit"]','#update-server','#update-route'])assert.equal(node(id).disabled,true,id);
 assert.equal(node('#update-refresh').disabled,false);
 failed=false;await context.readUpdate();
 for(const id of ['#update-form button[type="submit"]','#update-server','#update-route'])assert.equal(node(id).disabled,false,id);
 for(const id of ['#update-download','#update-install','#update-cancel'])assert.equal(node(id).disabled,true,id);
});
