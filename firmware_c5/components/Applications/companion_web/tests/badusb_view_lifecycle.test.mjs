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
const code=source.slice(source.indexOf('function renderBadUSB(){'),source.indexOf('\nlet heldTX='));
function fixture(){
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{value:id==='#script-path'?'/sdcard/test.txt':'0'});return nodes.get(id);};
 let pending,release;const calls=[];
 const context=vm.createContext({$,connectionEpoch:1,page:'badusb',panel:()=>'',keyboardLayouts:[],DataView,
 run:fn=>pending=fn(),confirmAction:async()=>true,encodeBadUSBRun:()=>new Uint8Array(),
 pickFile:()=>new Promise(resolve=>release=resolve),previewTextFile:async()=>{},showMouse:()=>new Promise(resolve=>release=resolve),
 link:{connected:false,command:async(_,op)=>{calls.push(op);return new Uint8Array(6);}}});
 vm.runInContext(code,context);context.renderBadUSB();context.link.connected=true;
 return {context,nodes,$,calls,pending:()=>pending,release:value=>release(value)};
}
for(const kind of ['page','reconnect','replacement','disconnect']){
 const retire=f=>{if(kind==='page')f.context.page='home';if(kind==='reconnect')f.context.connectionEpoch++;if(kind==='replacement')f.nodes.set('#script-form',{});if(kind==='disconnect')f.context.link.connected=false;};
 test(`BadUSB picker ignores ${kind}`,async()=>{
  const f=fixture();f.$('#badusb-pick').onclick();retire(f);f.release({path:'/sdcard/other.txt'});await f.pending();assert.equal(f.$('#script-path').value,'/sdcard/test.txt');
 });
 for(const action of ['script-stop','script-refresh','mouse-open'])test(`retired ${action} ignores ${kind}`,async()=>{
  const f=fixture();retire(f);await f.$('#'+action).onclick();assert.deepEqual(f.calls,[]);
 });
 test(`BadUSB consent ignores ${kind}`,async()=>{
  const f=fixture();let release;f.context.confirmAction=()=>new Promise(resolve=>release=resolve);
  f.$('#script-form').onsubmit({preventDefault(){}});retire(f);release(true);await f.pending();assert.deepEqual(f.calls,[]);
 });
 for(const failed of [false,true])test(`BadUSB status ${failed?'failure':'reply'} ignores ${kind}`,async()=>{
  const f=fixture();let finish;f.context.link.command=()=>new Promise((resolve,reject)=>finish=()=>failed?reject(Error('late failure')):resolve(Uint8Array.of(1)));
  const pending=f.context.readScriptStatus();retire(f);finish();await pending;assert.equal(f.$('#script-status').textContent,undefined);
 });
}
test('current BadUSB status updates activity and stop control',async()=>{
 const f=fixture();f.context.link.command=async()=>Uint8Array.of(1);await f.context.readScriptStatus();assert.match(f.$('#script-status').textContent,/Active/);assert.equal(f.$('#script-stop').disabled,false);
});
