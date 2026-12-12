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
import {createInteractiveAction} from '../src/interactive_action.mjs';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const gate=source.slice(source.indexOf('async function run(work, success) {'),source.indexOf('function panel('));
const binding=source.slice(source.indexOf("    $('#bluetooth-config-reload').onclick="),source.indexOf("    $('#bluetooth-refresh').onclick="));
function fixture(save=async()=>true){
 const nodes=new Map(),notices=[];let reads=0,saves=0;
 const get=id=>{if(!nodes.has(id))nodes.set(id,{disabled:false,textContent:'Ready',value:id==='#bluetooth-name'?'Highboy':'2',checked:true});return nodes.get(id);};
 const context=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),busy:false,connectionEpoch:0,survey:null,limits:{nameLimit:29,peerLimit:3},isSavingConfig:false,
  controls:{isConnected:true},link:{connected:true},$:get,notify:message=>notices.push(message),record:()=>{},
  loadConfig:async()=>{reads++;},saveBluetoothPreset:async(...args)=>{saves++;return save(...args);}});
 vm.runInContext(gate+'\n'+binding,context);
 return {context,get,notices,reads:()=>reads,saves:()=>saves,submit:()=>get('#bluetooth-config').onsubmit({preventDefault(){}})};
}
test('busy save leaves the form enabled and accepts a later retry',async()=>{
 const f=fixture();f.context.busy=true;await f.submit();
 assert.equal(f.saves(),0);assert.equal(f.context.isSavingConfig,false);
 assert.equal(f.get('#bluetooth-config-save').disabled,false);assert.equal(f.get('#bluetooth-config-reload').disabled,false);
 assert.equal(f.get('#bluetooth-config-status').textContent,'Ready');assert.match(f.notices[0],/finishing another request/);
 f.context.busy=false;await f.submit();
 assert.equal(f.saves(),1);assert.equal(f.reads(),1);assert.equal(f.context.isSavingConfig,false);
 assert.match(f.get('#bluetooth-config-status').textContent,/Saved to Highboy settings/);
});
test('pending save rejects duplicate submit and reload until checked completion',async()=>{
 let resolve;const f=fixture(()=>new Promise(done=>resolve=done));
 const pending=f.submit();assert.equal(f.context.isSavingConfig,true);assert.equal(f.get('#bluetooth-config-save').disabled,true);
 await f.submit();await f.get('#bluetooth-config-reload').onclick();assert.equal(f.saves(),1);assert.equal(f.reads(),0);
 resolve(true);await pending;assert.equal(f.reads(),1);assert.equal(f.get('#bluetooth-config-save').disabled,false);assert.equal(f.get('#bluetooth-config-reload').disabled,false);
});
for(const failure of ['storage','survey'])test(`failed ${failure} save restores controls for retry`,async()=>{
 const f=fixture(async()=>{throw Error('Storage write failed');});if(failure==='survey')f.context.survey={};
 await f.submit();assert.equal(f.context.isSavingConfig,false);assert.equal(f.context.busy,false);
 assert.equal(f.get('#bluetooth-config-save').disabled,false);assert.equal(f.get('#bluetooth-config-reload').disabled,false);
 assert.equal(f.reads(),0);assert.equal(f.saves(),failure==='survey'?0:1);
 assert.match(f.get('#bluetooth-config-status').textContent,failure==='survey'?/Finish discovery/:/Storage write failed/);
});
test('manual reload reports busy and remains usable',async()=>{
 const f=fixture();f.context.busy=true;await f.get('#bluetooth-config-reload').onclick();
 assert.equal(f.reads(),0);assert.match(f.notices[0],/finishing another request/);
 f.context.busy=false;await f.get('#bluetooth-config-reload').onclick();assert.equal(f.reads(),1);
});
