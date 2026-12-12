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
const turn=()=>new Promise(resolve=>setImmediate(resolve));
for(const retire of ['none','reconnect','navigation','replacement'])for(const fail of [false,true])test(`navigation cleanup completion ${retire}, error=${fail}`,async()=>{
 let handler,resolve,reject,renders=0;const errors=[];let content={};
 const ctx=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),page:'folder',connectionEpoch:1,busy:false,refreshTask:null,navigationSequence:0,$:()=>content,document:{addEventListener:(_,fn)=>{handler=fn;}},notify(){},
  leavePage:()=>new Promise((yes,no)=>{resolve=yes;reject=no;}),render:()=>{renders++;},run:async work=>{try{await work();}catch(error){errors.push(error.message);}}});
 vm.runInContext(source.slice(source.indexOf("document.addEventListener('click',event=>{"),source.indexOf("window.addEventListener('pagehide'")),ctx);
 handler({target:{closest:()=>({dataset:{page:'player'}})}});
 if(retire==='reconnect')ctx.connectionEpoch++;if(retire==='navigation')ctx.page='home';if(retire==='replacement')content={};
 if(fail)reject(Error('Stop failed'));else resolve();await turn();
 assert.equal(renders,retire==='none'&&!fail?1:0);
 assert.deepEqual(errors,retire==='none'&&fail?['Stop failed']:[]);
});
for(const origin of ['infrared','subghz','player','scripts'])for(const stage of ['screen','radio','command'])test(`retired ${origin} cleanup stops after ${stage}`,async()=>{
 const calls=[];let resolve;const wait=()=>new Promise(done=>resolve=done);
 const ctx=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),page:origin,connectionEpoch:1,screenRunning:true,spectrumView:{},playerSequence:{cancel(){}},disposeSurvey(){},
  link:{connected:true,command:async(category,op)=>{calls.push([category,op]);return stage==='command'?wait():new Uint8Array(18);}},
  stopScreen:async()=>{calls.push('screen');if(stage==='screen')await wait();},stopRadio:async()=>{calls.push('radio');if(stage==='radio')await wait();},Date,setTimeout});
 vm.runInContext(source.slice(source.indexOf('async function leavePage(){'),source.indexOf("document.addEventListener('click',event=>{")),ctx);
 const pending=ctx.leavePage();await turn();const count=calls.length;
 ctx.connectionEpoch++;resolve(new Uint8Array(18));await pending;
 assert.equal(calls.length,count);
 if(origin==='subghz'&&stage==='command')assert.notEqual(ctx.spectrumView,null);
});

for(const size of [0,17])test(`player navigation rejects incomplete stop status: ${size}`,async()=>{
 const ctx=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),page:'player',connectionEpoch:1,screenRunning:false,playerSequence:{cancel(){}},disposeSurvey(){},stopRadio:async()=>{},
  link:{connected:true,command:async(_,op)=>op===0x13?new Uint8Array(size):new Uint8Array()},Date,setTimeout});
 vm.runInContext(source.slice(source.indexOf('async function leavePage(){'),source.indexOf("document.addEventListener('click',event=>{")),ctx);
 await assert.rejects(ctx.leavePage(),/Invalid player stop status/);
});

function refreshNavigationFixture(){
 let handler,finishRead;let content={};const calls=[],messages=[];
 const ctx=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),page:'settings',connectionEpoch:1,busy:false,refreshTask:null,navigationSequence:0,state:{},
  $:()=>content,document:{addEventListener:(_,fn)=>handler=fn},notify:text=>messages.push(text),record(){},
  parseFirmwareState:()=>({}),applyState(){},readBattery:async()=>calls.push('battery'),
  link:{connected:true,command:async(_,op)=>{calls.push(op);if(op===0x46)await new Promise(resolve=>finishRead=resolve);return Uint8Array.of(1,0,0,0);}},
  leavePage:async()=>calls.push('cleanup'),render:()=>calls.push('render')});
 const extract=(from,to)=>source.slice(source.indexOf(from),source.indexOf(to,source.indexOf(from)));
 vm.runInContext(extract('async function run(work, success) {','function panel(')+
  extract('async function refresh(){','function resetDeviceState(){')+
  extract("document.addEventListener('click',event=>{","window.addEventListener('pagehide'"),ctx);
 return {ctx,calls,messages,click:page=>handler({target:{closest:()=>({dataset:{page}})}}),
  finish:()=>finishRead(),replace:()=>{content={};}};
}
for(const retire of ['none','disconnect','replacement','newer destination','origin'])test(`navigation waits for telemetry and respects ${retire}`,async()=>{
 const f=refreshNavigationFixture(),refresh=f.ctx.refresh();
 f.click('folder');assert.equal(f.ctx.page,'settings');assert.deepEqual(f.calls,[0x46]);
 if(retire==='disconnect'){f.ctx.connectionEpoch++;f.ctx.link.connected=false;}
 if(retire==='replacement')f.replace();
 if(retire==='newer destination')f.click('player');
 if(retire==='origin')f.click('settings');
 f.finish();await refresh;await turn();
 const navigated=['none','newer destination'].includes(retire);
 assert.equal(f.ctx.page,navigated?(retire==='none'?'folder':'player'):'settings');
 assert.equal(f.calls.filter(value=>value==='cleanup').length,navigated?1:0);
 assert.equal(f.calls.filter(value=>value==='render').length,navigated?1:0);
 assert.deepEqual(f.messages,[]);assert.equal(f.ctx.refreshTask,null);assert.equal(f.ctx.busy,false);
});
test('navigation does not queue behind a transfer or cancel an already running cleanup',async()=>{
 const f=refreshNavigationFixture();let finish;
 const transfer=f.ctx.run(()=>new Promise(resolve=>finish=resolve));f.click('folder');
 finish();await transfer;await turn();assert.equal(f.ctx.page,'settings');assert.ok(!f.calls.includes('cleanup'));
 let release;f.ctx.leavePage=()=>new Promise(resolve=>release=resolve);
 f.click('folder');f.click('player');release();await turn();
 assert.equal(f.ctx.page,'folder');assert.equal(f.messages.length,2);assert.equal(f.ctx.busy,false);
});
