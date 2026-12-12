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
const handlers=['readBluetoothIdentity','readWifiIdentity'].map(name=>{
 const match=source.match(new RegExp('^async function '+name+'\\(\\)\\{\n[\\s\\S]*?^\\}', 'm'));
 assert.ok(match,`Missing production handler ${name}`);return match[0];
}).join('\n');
for(const radio of ['wifi','bluetooth'])for(const change of ['none','navigation','replacement','disconnect'])for(const stage of radio==='wifi'?[0,1,2]:[0])test(`${radio} identity ${change} at ${stage}`,async()=>{
 const nodes=new Map(['#wifi-station','#wifi-hotspot','#bluetooth-identity','#bluetooth-start','#bluetooth-stop','#bluetooth-advertise','#bluetooth-quiet'].map(key=>[key,{}]));
 let resolve;const calls=[],rows=[];
 const context=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),page:radio,$:id=>nodes.get(id),Uint8Array,state:{bluetooth:'Unchanged'},
  link:{connected:true,command:(_,op)=>{calls.push(op);return new Promise(done=>resolve=done);}},
  parseBluetoothIdentity:()=>({running:true,initialized:true,mac:'test',connections:0}),
  parseWifiIdentity:()=>({ip:'192.168.4.1',mac:'test',netmask:'255.255.255.0',gateway:'0.0.0.0'}),
  parseHotspotStatus:()=>({ssid:'Highboy',security:'WPA2',channel:1,maxClients:4,hidden:false}),
  diagnosticRows:(id,value)=>rows.push([id,value])});
 vm.runInContext(handlers,context);
 const pending=radio==='wifi'?context.readWifiIdentity():context.readBluetoothIdentity();
 for(let i=0;i<stage;i++){resolve(new Uint8Array());await new Promise(done=>setImmediate(done));}
 const count=rows.length;
 if(change==='navigation')context.page='dev';
 if(change==='disconnect')context.link.connected=false;
 if(change==='replacement')for(const key of nodes.keys())nodes.set(key,{});
 resolve(new Uint8Array());
 if(change==='none')for(let i=stage+1;i<(radio==='wifi'?3:1);i++){await new Promise(done=>setImmediate(done));resolve(new Uint8Array());}
 await pending;
 if(change==='none'){assert.equal(rows.length,radio==='wifi'?2:1);assert.equal(calls.length,radio==='wifi'?3:1);}
 else{assert.equal(rows.length,count);assert.equal(calls.length,stage+1);assert.equal(context.state.bluetooth,'Unchanged');}
});

for(const selector of ['#bluetooth-refresh','#bluetooth-start','#bluetooth-stop','#bluetooth-advertise','#bluetooth-quiet']){
 test(`${selector} reports contention without changing radio state, then accepts retry`,async()=>{
  const controls=new Map(),notifications=[],commands=[];let reads=0;
  const context=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),busy:true,connectionEpoch:0,survey:null,
   $:id=>{if(!controls.has(id))controls.set(id,{});return controls.get(id);},
   notify:message=>notifications.push(message),record:()=>{},
   link:{connected:true,command:async(category,op)=>commands.push([category,op])},
   readBluetoothIdentity:async()=>{reads++;}});
  const gate=source.slice(source.indexOf('async function run(work, success) {'),source.indexOf('function panel('));
  const bindings=source.slice(source.indexOf("    $('#bluetooth-refresh').onclick="),source.indexOf('    if(link.connected)void run(async()=>{await readBluetoothIdentity();await loadConfig();});'));
  vm.runInContext(gate+'\n'+bindings,context);
  await controls.get(selector).onclick();
  assert.equal(reads,0);assert.deepEqual(commands,[]);
  assert.equal(notifications.length,1);assert.match(notifications[0],/finishing another request/);
  context.busy=false;await controls.get(selector).onclick();
  assert.equal(reads,1);
  const op={'#bluetooth-start':0x56,'#bluetooth-stop':0x57,'#bluetooth-advertise':0x59,'#bluetooth-quiet':0x5a}[selector];
  assert.deepEqual(commands,op===undefined?[]:[[2,op]]);
  assert.equal(context.busy,false);
 });
}
