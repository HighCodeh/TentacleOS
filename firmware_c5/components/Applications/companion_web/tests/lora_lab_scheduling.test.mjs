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
const section=(from,to)=>source.slice(source.indexOf(from),source.indexOf(to,source.indexOf(from)));
function fixture(){
 const button={},calls=[];let close,opens=0;
 const context=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),busy:false,connectionEpoch:1,page:'lora',state:{},$:()=>button,
  link:{connected:true,command:async(category,op)=>{calls.push(op);return op===2?Uint8Array.of(1,0,0,0):new Uint8Array();}},
  showLoRaLab:()=>{opens++;return new Promise(resolve=>close=resolve);},parseFirmwareState:()=>({}),applyState:()=>{},record:()=>{},notify:()=>{}});
 vm.runInContext(section('async function run(work, success) {','function panel(')+section('async function refresh(){','function resetDeviceState(){'),context);
 vm.runInContext(source.match(/\$\('#lora-lab-open'\)\.onclick=.*;/)[0],context);
 return {button,context,calls,get opens(){return opens;},close:()=>close()};
}
test('Radio Lab owns the shared command gate until closed; background refresh resumes afterwards',async()=>{
 const f=fixture(),open=f.button.onclick();assert.equal(f.context.busy,true);assert.equal(f.opens,1);
 await f.context.refresh();await f.context.refresh();assert.deepEqual(f.calls,[]);
 await f.button.onclick();assert.equal(f.opens,1);
 f.close();await open;assert.equal(f.context.busy,false);
 await f.context.refresh();assert.deepEqual(f.calls,[0x46,2]);
});
test('an existing refresh must drain before Radio Lab can open',async()=>{
 const f=fixture();let release;
 f.context.link.command=async(_,op)=>{f.calls.push(op);if(op===0x46)await new Promise(resolve=>release=resolve);return op===2?Uint8Array.of(1,0,0,0):new Uint8Array();};
 const refresh=f.context.refresh();await f.button.onclick();assert.equal(f.opens,0);
 release();await refresh;const open=f.button.onclick();assert.equal(f.opens,1);f.close();await open;
});
test('disconnect retirement cannot publish old success and releases the shared gate after dialog cleanup',async()=>{
 const f=fixture(),open=f.button.onclick();f.context.link.connected=false;f.context.connectionEpoch++;
 await f.context.refresh();assert.deepEqual(f.calls,[]);f.close();await open;assert.equal(f.context.busy,false);
});
