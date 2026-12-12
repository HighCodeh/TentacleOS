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

import {parseScriptStatus,scriptPermissions,validateScriptFile} from '../src/script_status.mjs';
import test from 'node:test';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {readFileSync} from 'node:fs';

const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const statusCode=source.slice(source.indexOf('async function readLuaStatus(background=false){'),source.indexOf('function hex(bytes)'));
function fixture(){
 const elements=new Map();
 const $=key=>{if(!elements.has(key))elements.set(key,{dataset:{name:'led.js'},classList:{remove(){},add(){}}});return elements.get(key);};
 const data=new Uint8Array(16);data[0]=1;data[1]=1;
 const view=new DataView(data.buffer);view.setUint32(3,42,true);view.setUint32(7,32,true);
 const context=vm.createContext({connectionEpoch:0,scriptStatusSequence:0,$,page:'scripts',scriptGeneration:0,DataView,parseScriptStatus,scriptPermissions,
  decode:bytes=>new TextDecoder().decode(bytes),link:{connected:true,addEventListener:(name,callback)=>{if(name==='disconnected')elements.set('disconnect',callback);},command:async(cat,op)=>{
   assert.equal(cat,0);assert.equal(op,0x5e);return data;
  }}});
 vm.runInContext(statusCode,context);
 return {context,$,data};
}
test('remote UI capability permits consent and explains display restriction',async()=>{
 const {context,$}=fixture();
 await context.readLuaStatus();
 assert.equal(context.scriptGeneration,42);
 assert.equal($('#lua-consent').hidden,false);
 assert.equal($('#lua-allow').disabled,false);
 assert.match($('#lua-caps').textContent,/Control LED/);
 assert.match($('#lua-caps').textContent,/screen takeover blocked/);
 assert.equal($('#lua-run').disabled,true);
 assert.equal($('#lua-stop').disabled,false);
});
test('cancelled script displays Stopped with separate VM details and retires them on refresh',async()=>{
 const {context,$}=fixture();
 const error=new TextEncoder().encode('InternalError: Script stopped');
 const data=new Uint8Array(16+error.length);data[2]=2;data[12]=error.length;data.set(error,16);
 context.link.command=async()=>data;
 await context.readLuaStatus();
 assert.equal($('#lua-status').textContent,'Stopped');
 assert.equal($('#lua-diagnostic').hidden,false);
 assert.equal($('#lua-error').textContent,'InternalError: Script stopped');
 let resolve;context.link.command=()=>new Promise(r=>resolve=r);
 const pending=context.readLuaStatus();assert.equal($('#lua-diagnostic').hidden,true);
 const running=new Uint8Array(16);running[0]=1;resolve(running);await pending;
 assert.equal($('#lua-status').textContent,'Running');assert.equal($('#lua-diagnostic').hidden,true);
 assert.equal($('#lua-error').textContent,'');
});
test('script status ignores retired page and rejects malformed output lengths',async()=>{
 const {context,$,data}=fixture();
 context.page='wifi';await context.readLuaStatus();
 assert.equal(context.scriptGeneration,0);
 assert.equal($('#lua-status').textContent,undefined);
 context.page='scripts';data[11]=1;
 await assert.rejects(context.readLuaStatus(),/output/);
 assert.equal(context.scriptGeneration,0);
});

test('disconnect hides consent and disables execution without claiming stop completion',async()=>{
 const {context,$}=fixture();await context.readLuaStatus();$('disconnect')();
 assert.equal($('#lua-consent').hidden,true);assert.equal($('#lua-allow').disabled,true);
 assert.equal($('#lua-run').disabled,true);assert.equal($('#lua-stop').disabled,true);
 assert.match($('#lua-status').textContent,/Reconnect to confirm/);
});

const pickStart=source.indexOf("  $('#lua-pick').onclick=",source.indexOf('function renderScripts()'));
const pickEnd=source.indexOf("  $('#lua-run').onclick=",pickStart);
assert.ok(pickStart>=0&&pickEnd>pickStart);
function pickerFixture(){
 const nodes=new Map([['#lua-pick',{}],['#lua-file',{dataset:{}}],['#lua-run',{disabled:true}],['#lua-review',{disabled:true}],['#lua-file-meta',{}]]);
 let resolve,refreshes=0;const previews=[];
 const context=vm.createContext({connectionEpoch:0,scriptStatusSequence:0,$:id=>nodes.get(id),page:'scripts',link:{connected:true},runInteractive:fn=>fn(),validateScriptFile,
  pickFile:()=>new Promise(r=>resolve=r),previewTextFile:async(link,file)=>{previews.push(file);},readLuaStatus:async()=>{refreshes++;}});
 vm.runInContext(source.slice(pickStart,pickEnd),context);
 return {context,nodes,previews,resolve:file=>resolve(file?{size:12,...file}:file),refreshes:()=>refreshes};
}
test('script picker consults native state instead of enabling Run directly',async()=>{
 const f=pickerFixture(),pending=f.nodes.get('#lua-pick').onclick();
 f.resolve({path:'/sdcard/scripts/demo.lua',name:'demo.lua'});await pending;
 assert.equal(f.nodes.get('#lua-file').dataset.name,'demo.lua');
 assert.equal(f.refreshes(),1);assert.equal(f.nodes.get('#lua-run').disabled,true);
});
for(const retired of ['page','disconnect','replacement','reconnect'])test('script picker discards result after '+retired,async()=>{
 const f=pickerFixture(),selected=f.nodes.get('#lua-file'),pending=f.nodes.get('#lua-pick').onclick();
 if(retired==='reconnect')f.context.connectionEpoch++;
 else if(retired==='page')f.context.page='wifi';
 else if(retired==='disconnect')f.context.link.connected=false;
 else f.nodes.set('#lua-file',{dataset:{}});
 f.resolve({path:'/sdcard/scripts/demo.lua',name:'demo.lua'});await pending;
 assert.equal(selected.dataset.name,undefined);assert.equal(f.refreshes(),0);
});

for(const name of ['space name.lua','.hidden.js','é.js','a'.repeat(61)+'.js'])test('script picker rejects native-ineligible '+name,async()=>{
 const f=pickerFixture(),pending=f.nodes.get('#lua-pick').onclick();
 f.resolve({path:'/sdcard/scripts/'+name,name});await assert.rejects(pending,/script name/);
 assert.equal(f.nodes.get('#lua-file').dataset.name,undefined);assert.equal(f.refreshes(),0);
});
test('script picker accepts native maximum length and rejects nested paths',()=>{
 const name='a'.repeat(60)+'.js';assert.equal(validateScriptFile({name,path:'/sdcard/scripts/'+name}),name);
 assert.throws(()=>validateScriptFile({name:'ok.lua',path:'/sdcard/scripts/nested/ok.lua'}),/directly/);
 for(const name of ['x.JS','x.lua.txt','x','../x.js','x\\y.js'])assert.throws(()=>validateScriptFile({name,path:'/sdcard/scripts/'+name}));
});

for(const failure of ['timeout','malformed'])test('script state failure keeps Stop available but blocks execution and consent: '+failure,async()=>{
 const {context,$,data}=fixture();await context.readLuaStatus();
 const command=context.link.command;
 if(failure==='timeout')context.link.command=async()=>{throw Error('timeout');};else data[11]=1;
 await assert.rejects(context.readLuaStatus());
 assert.equal($('#lua-stop').disabled,false);assert.equal($('#lua-run').disabled,true);
 assert.equal($('#lua-allow').disabled,true);assert.equal($('#lua-deny').disabled,true);assert.equal($('#lua-consent').hidden,true);
 assert.match($('#lua-status').textContent,/Stop is available/);
 context.link.command=command;data[11]=0;data[0]=0;data[1]=0;
 await context.readLuaStatus();assert.equal($('#lua-stop').disabled,true);assert.equal($('#lua-run').disabled,false);
});

const startBegin=source.indexOf("  $('#lua-run').onclick=",pickStart);
const startEnd=source.indexOf("  $('#lua-stop').onclick=",startBegin);
function startFixture(){
 const nodes=new Map([['#lua-run',{disabled:false}],['#lua-stop',{disabled:true}],['#lua-file',{dataset:{name:'demo.lua'}}],['#lua-status',{classList:{add(){},remove(){}}}]]);
 let accept,reject,reads=0;const calls=[];
 const context=vm.createContext({connectionEpoch:0,scriptStatusSequence:0,$:id=>nodes.get(id),page:'scripts',encode:text=>new TextEncoder().encode(text),runInteractive:fn=>fn(),readLuaStatus:async()=>{reads++;},link:{connected:true,command:async(cat,op,data)=>{calls.push([cat,op,new TextDecoder().decode(data)]);return new Promise((a,r)=>{accept=a;reject=r;});}}});
 vm.runInContext(source.slice(startBegin,startEnd),context);
 return {context,nodes,calls,accept:()=>accept(),reject:()=>reject(Error('timeout')),reads:()=>reads};
}
test('script uncertain start blocks replay and exposes Stop',async()=>{
 const f=startFixture(),pending=f.nodes.get('#lua-run').onclick();
 assert.equal(f.nodes.get('#lua-run').disabled,true);f.reject();await assert.rejects(pending,/timeout/);
 assert.equal(f.nodes.get('#lua-stop').disabled,false);assert.equal(f.nodes.get('#lua-run').disabled,true);
 assert.match(f.nodes.get('#lua-status').textContent,/not confirmed/);
 await f.nodes.get('#lua-run').onclick();assert.equal(f.calls.length,1);assert.equal(f.reads(),0);
});
for(const retirement of ['page','disconnect','replacement'])test('script start late failure leaves retired controls untouched: '+retirement,async()=>{
 const f=startFixture(),pending=f.nodes.get('#lua-run').onclick(),old=f.nodes.get('#lua-status');
 if(retirement==='page')f.context.page='wifi';else if(retirement==='disconnect')f.context.link.connected=false;else f.nodes.set('#lua-status',{textContent:'New view',classList:{add(){},remove(){}}});
 f.reject();await pending;assert.equal(old.textContent,'Starting script…');assert.equal(f.nodes.get('#lua-stop').disabled,true);assert.equal(f.reads(),0);
});
test('script acknowledged start queries interpreter state once',async()=>{
 const f=startFixture(),pending=f.nodes.get('#lua-run').onclick();f.accept();await pending;
 assert.deepEqual(f.calls,[[0,0x5d,'demo.lua']]);assert.equal(f.reads(),1);
});

test('script status ignores late consent after reconnecting on the same panel',async()=>{
 const {context,$,data}=fixture();let resolve;
 context.link.command=()=>new Promise(done=>resolve=done);
 const pending=context.readLuaStatus();context.connectionEpoch++;$('disconnect')();context.link.connected=true;
 resolve(data);await pending;
 assert.equal($('#lua-consent').hidden,true);assert.equal($('#lua-allow').disabled,true);
 assert.equal(context.scriptGeneration,0);assert.match($('#lua-status').textContent,/Reconnect/);
});
test('older script status cannot overwrite a newer interpreter snapshot',async()=>{
 const {context,$,data}=fixture();const replies=[];
 context.link.command=()=>new Promise(done=>replies.push(done));
 const older=context.readLuaStatus(),newer=context.readLuaStatus();
 const idle=data.slice();idle[0]=0;idle[1]=0;new DataView(idle.buffer).setUint32(3,43,true);
 replies[1](idle);await newer;const message=$('#lua-status').textContent;
 replies[0](data);await older;
 assert.equal(context.scriptGeneration,43);assert.equal($('#lua-status').textContent,message);
 assert.equal($('#lua-consent').hidden,true);assert.equal($('#lua-run').disabled,false);
});
test('script start acknowledgement after reconnect does not poll the new session',async()=>{
 const f=startFixture(),pending=f.nodes.get('#lua-run').onclick();f.context.connectionEpoch++;
 f.accept();await pending;assert.equal(f.reads(),0);
});

for(const action of ['stop','allow','deny'])for(const outcome of ['success','failure','reconnect-success','reconnect-failure'])test(`script ${action}: ${outcome}`,async()=>{
 const nodes=new Map();const $=id=>{if(!nodes.has(id))nodes.set(id,{hidden:false,disabled:false,classList:{add(){}}});return nodes.get(id);};
 let resolve,reject,reads=0,payload,op;
 const ctx=vm.createContext({connectionEpoch:1,page:'scripts',scriptGeneration:42,$,runInteractive:work=>work(),readLuaStatus:async()=>reads++,
 link:{connected:true,command:async(category,operation,data)=>{assert.equal(category,0);op=operation;payload=data;return new Promise((yes,no)=>{resolve=yes;reject=no;});}}});
 const begin=source.indexOf("  $('#lua-stop').onclick=",source.indexOf('function renderScripts()')),end=source.indexOf('  if(link.connected)void run(readLuaStatus);',begin);
 vm.runInContext(source.slice(begin,end),ctx);const pending=$('#lua-'+action).onclick();
 assert.equal(op,action==='stop'?0x5f:0x60);
 if(action!=='stop'){assert.equal(new DataView(payload.buffer).getUint32(0,true),42);assert.equal(payload[4],action==='allow'?1:0);assert.equal($('#lua-allow').disabled,true);}
 const retired=outcome.startsWith('reconnect');if(retired){ctx.connectionEpoch++;$('#lua-status').textContent='New session';}
 if(outcome.endsWith('failure'))reject(Error('timeout'));else resolve();
 if(outcome==='failure')await assert.rejects(pending,/timeout/);else await pending;
 assert.equal(reads,outcome==='success'?1:0);
 if(retired)assert.equal($('#lua-status').textContent,'New session');
 if(outcome==='failure')assert.match($('#lua-status').textContent,/not confirmed/);
});


test('background status preserves visible consent until a current reply arrives',async()=>{
 const {context,$,data}=fixture();await context.readLuaStatus();
 const before=$('#lua-status').textContent;let resolve;
 context.link.command=()=>new Promise(r=>resolve=r);
 const pending=context.readLuaStatus(true);
 assert.equal($('#lua-consent').hidden,false);assert.equal($('#lua-allow').disabled,false);
 assert.equal($('#lua-status').textContent,before);
 const completed=data.slice();completed[0]=0;completed[1]=0;resolve(completed);await pending;
 assert.equal($('#lua-consent').hidden,true);assert.equal($('#lua-allow').disabled,true);
 assert.equal($('#lua-run').disabled,false);
});
test('failed background status retires consent instead of retaining stale approval',async()=>{
 const {context,$}=fixture();await context.readLuaStatus();
 context.link.command=async()=>{throw Error('timeout');};
 await assert.rejects(context.readLuaStatus(true),/timeout/);
 assert.equal($('#lua-consent').hidden,true);assert.equal($('#lua-allow').disabled,true);
 assert.equal($('#lua-deny').disabled,true);assert.equal($('#lua-stop').disabled,false);
});

for(const [name,language] of [['demo.lua','Lua'],['demo.js','JavaScript']])test('script review uses selected metadata without executing '+language,async()=>{
 const f=pickerFixture(),pending=f.nodes.get('#lua-pick').onclick();
 f.resolve({name,path:'/sdcard/scripts/'+name,size:4096});await pending;
 assert.equal(f.nodes.get('#lua-file-meta').textContent,language+' · 4096 bytes · microSD');
 assert.equal(f.nodes.get('#lua-review').disabled,false);
 await f.nodes.get('#lua-review').onclick();
 assert.deepEqual(f.previews,[{name,path:'/sdcard/scripts/'+name,size:4096}]);
 assert.equal(f.refreshes(),1);assert.equal(f.nodes.get('#lua-run').disabled,true);
});
for(const retired of ['page','disconnect','replacement','reconnect','button'])test('script review does not read files after '+retired,async()=>{
 const f=pickerFixture(),pending=f.nodes.get('#lua-pick').onclick();
 f.resolve({name:'demo.lua',path:'/sdcard/scripts/demo.lua'});await pending;
 const review=f.nodes.get('#lua-review');
 if(retired==='page')f.context.page='wifi';
 else if(retired==='disconnect')f.context.link.connected=false;
 else if(retired==='reconnect')f.context.connectionEpoch++;
 else f.nodes.set(retired==='button'?'#lua-review':'#lua-file',{});
 await review.onclick();assert.equal(f.previews.length,0);
});
for(const size of [-1,NaN,1.5,undefined])test('invalid script size cannot enable preview: '+size,async()=>{
 const f=pickerFixture(),pending=f.nodes.get('#lua-pick').onclick();
 f.resolve({name:'demo.lua',path:'/sdcard/scripts/demo.lua',size});await assert.rejects(pending,/file size/);
 assert.equal(f.nodes.get('#lua-review').disabled,true);assert.equal(f.nodes.get('#lua-file').dataset.name,undefined);
});
test('cancelled script picker preserves the previous review',async()=>{
 const f=pickerFixture();let pending=f.nodes.get('#lua-pick').onclick();
 f.resolve({name:'demo.lua',path:'/sdcard/scripts/demo.lua'});await pending;
 pending=f.nodes.get('#lua-pick').onclick();f.resolve(null);await pending;
 await f.nodes.get('#lua-review').onclick();assert.equal(f.previews.length,1);assert.equal(f.previews[0].name,'demo.lua');
});
