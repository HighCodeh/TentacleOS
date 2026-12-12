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
const code=source.slice(source.indexOf('function renderUpdate(){'),source.indexOf('async function readUpdate(){'));
function fixture(){
 const nodes=new Map();const node=id=>{if(!nodes.has(id))nodes.set(id,{value:'0'});return nodes.get(id);};
 const calls=[],notices=[];let reads=0,resolve,reject;
 const context=vm.createContext({page:'update',connectionEpoch:0,savedUpdateHost:'192.168.1.2',Uint8Array,
  $:node,panel:()=>'',encode:s=>new TextEncoder().encode(s),concat:(...parts)=>new Uint8Array(parts.flatMap(p=>Array.from(p))),
  confirmAction:async()=>true,notify:message=>notices.push(message),run:fn=>fn(),readUpdate:async()=>{reads++;},
  link:{connected:true,command:(_,op,payload)=>{calls.push({op,payload});return new Promise((yes,no)=>{resolve=yes;reject=no;});}}});
 vm.runInContext(code,context);context.renderUpdate();
 return {context,node,nodes,calls,notices,reads:()=>reads,resolve:()=>resolve(),reject:()=>reject(Error('old timeout'))};
}
for(const button of ['update-download','update-install','update-cancel']){
 for(const retirement of ['navigation','replacement','reconnect']){
  for(const outcome of ['resolve','reject'])test(`${button} ignores ${outcome} after ${retirement}`,async()=>{
   const f=fixture(),initialReads=f.reads();const pending=f.node('#'+button).onclick();await new Promise(setImmediate);
   assert.equal(f.calls.length,1);
   if(retirement==='navigation')f.context.page='home';
   if(retirement==='replacement')f.nodes.set('#update-form',{});
   if(retirement==='reconnect')f.context.connectionEpoch++;
   f[outcome]();await pending;
   assert.equal(f.reads(),initialReads);assert.equal(f.notices.length,0);
  });
 }
 test(`${button} from a retired panel sends no command`,async()=>{
  const f=fixture();f.context.connectionEpoch++;
  await f.node('#'+button).onclick();assert.equal(f.calls.length,0);
 });
 test(`${button} completes in its current session`,async()=>{
  const f=fixture(),initialReads=f.reads();const pending=f.node('#'+button).onclick();await new Promise(setImmediate);
  assert.equal(f.calls[0].op,button==='update-cancel'?0x5c:0x5a);
  f.resolve();await pending;assert.equal(f.reads(),initialReads+1);
  assert.equal(f.notices.length,button==='update-install'?1:0);
 });
}

test('OTA Refresh status queries only its current panel without starting an update',async()=>{
 const f=fixture(),initialReads=f.reads();await f.node('#update-refresh').onclick();
 assert.equal(f.reads(),initialReads+1);assert.deepEqual(f.calls,[]);
 f.context.connectionEpoch++;await f.node('#update-refresh').onclick();
 assert.equal(f.reads(),initialReads+1);assert.deepEqual(f.calls,[]);
});

for(const retirement of ['navigation','reconnect','disconnect'])test(`OTA install decision cancelled by ${retirement}`,async()=>{
 const f=fixture();let release;f.context.confirmAction=()=>new Promise(resolve=>release=resolve);
 const pending=f.node('#update-install').onclick();
 if(retirement==='navigation')f.context.page='home';
 if(retirement==='reconnect')f.context.connectionEpoch++;
 if(retirement==='disconnect')f.context.link.connected=false;
 release(true);await pending;assert.deepEqual(f.calls,[]);assert.deepEqual(f.notices,[]);
});
