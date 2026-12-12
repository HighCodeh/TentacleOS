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
import {SettingsQueue} from '../src/settings_queue.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf('  const load=()=>{',source.indexOf('function renderSettings(){'));
const end=source.indexOf('  load();',start);
const code=source.slice(start,end);
const turn=()=>new Promise(done=>setImmediate(done));
for(const change of ['replacement','disconnect','failure'])for(let stage=0;stage<8;stage++)test(`settings ${change} at read ${stage}`,async()=>{
 const status={},retry={};let current=status,resolve,reject,done,error;
 const calls=[];
 const ctx=vm.createContext({statusElement:status,busy:false,Uint8Array,$:id=>id==='#settings-status'?current:id==='#settings-retry'?retry:null,
  link:{connected:true,command:(_,op,data)=>{calls.push(data[0]);return new Promise((yes,no)=>{resolve=yes;reject=no;});}},
  run:fn=>{done=fn().catch(e=>error=e);}});
 vm.runInContext(code,ctx);retry.onclick();
 for(let i=0;i<stage;i++){resolve(new Uint8Array());await turn();}
 if(change==='replacement')current={};
 if(change==='disconnect')ctx.link.connected=false;
 if(change==='failure')reject(Error('read timeout'));else resolve(new Uint8Array());
 await done;assert.equal(calls.length,stage+1);
 if(change==='failure'){assert.match(status.textContent,/Could not read settings: read timeout/);assert.equal(retry.hidden,false);assert.match(error.message,/timeout/);}
 else{assert.equal(error,undefined);assert.equal(retry.hidden,true);assert.equal(status.textContent,'Reading Highboy settings…');}
});

for(const brightness of [0,37,80,100])test(`settings retry preserves saved brightness ${brightness} without writing`,async()=>{
 const nodes=new Map();const node=id=>{if(!nodes.has(id))nodes.set(id,{disabled:true,options:[],append(x){this.options.push(x);},replaceChildren(){this.options=[];},querySelectorAll(){return [node('#brightness')];}});return nodes.get(id);};
 const status=node('#settings-status');node('#brightness').options.push({value:'',textContent:'Connect to read'});let fail=true,done,error;
 const responses=new Map([[0,Uint8Array.of(brightness,1,120,0,1)],[1,Uint8Array.of(50,1)],[3,Uint8Array.of(40)],[4,Uint8Array.of(1)],[5,new Uint8Array(9)],[7,Uint8Array.of(1)],[9,Uint8Array.of(60)],[6,new Uint8Array()]]);
 const settingsQueue=new SettingsQueue({send:async()=>{},isBusy:()=>false,onResult:()=>{}});settingsQueue.failures.set(0,Error('previous save failed'));
 const ctx=vm.createContext({settingsQueue,statusElement:status,busy:false,Uint8Array,DataView,Array,$:node,ledColorNames:['info','warning','error'],
  document:{createElement:()=>({})},parseLEDColors:()=>['#111111','#222222','#333333'],parseChargeLimits:()=>({options:[300,500],selected:300}),readBattery:async()=>{},
  link:{connected:true,command:async(_,op,data)=>{assert.equal(op,0x4b);if(fail)throw Error('retry me');return responses.get(data[0]);}},
  run:fn=>{done=fn().catch(e=>error=e);}});
 vm.runInContext(code,ctx);node('#settings-retry').onclick();await done;assert.equal(node('#settings-retry').hidden,false);
 fail=false;error=null;node('#settings-retry').onclick();await done;assert.equal(error,null);assert.equal(node('#settings-retry').hidden,true);assert.equal(node('#brightness').disabled,false);assert.equal(node('#brightness').value,brightness);assert.equal(node('#screen-timeout').value,120);assert.match(status.textContent,/applied automatically/);assert.equal(settingsQueue.failures.size,0);assert.ok(node('#brightness').options.some(option=>option.value!==''&&Number(option.value)===brightness));
});


for(const [section,index,value] of [[0,0,101],[0,1,0],[0,1,3],[0,4,2],[1,0,101],[1,1,2],[3,0,101]])test(`settings rejects invalid section ${section} byte ${index} before enabling editing`,async()=>{
 const nodes=new Map(),node=id=>{if(!nodes.has(id))nodes.set(id,{disabled:true});return nodes.get(id);};
 const status=node('#settings-status');let done,error;
 const responses=new Map([[0,Uint8Array.of(80,1,120,0,1)],[1,Uint8Array.of(50,1)],[3,Uint8Array.of(40)],[4,Uint8Array.of(1)],[5,new Uint8Array(9)],[7,Uint8Array.of(1)],[9,Uint8Array.of(60)],[6,new Uint8Array()]]);
 responses.get(section)[index]=value;
 const ctx=vm.createContext({statusElement:status,busy:false,Uint8Array,$:node,
  parseLEDColors:()=>[],parseChargeLimits:()=>({}),
  link:{connected:true,command:async(_,op,payload)=>responses.get(payload[0])},run:fn=>{done=fn().catch(e=>error=e);}});
 vm.runInContext(code,ctx);node('#settings-retry').onclick();await done;
 assert.match(error.message,/Invalid settings values/);assert.equal(node('#settings-retry').hidden,false);
 assert.equal(node('#brightness').disabled,true);assert.equal(node('#brightness').value,undefined);
});
