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
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
import {parseScriptStatus,scriptPermissions} from '../src/script_status.mjs';
function snapshot(){
 const name=new TextEncoder().encode('hello.lua'),output=new TextEncoder().encode('Hello!');
 const b=new Uint8Array(16+name.length+output.length),v=new DataView(b.buffer);
 b[0]=1;b[1]=1;b[11]=name.length;v.setUint16(13,output.length,true);v.setUint32(3,42,true);v.setUint32(7,0x29,true);b.set(name,16);b.set(output,16+name.length);return b;
}
test('script status decodes sliced buffers and consent permissions',()=>{
 const b=snapshot(),padded=new Uint8Array(b.length+8);padded.set(b,4);
 const info=parseScriptStatus(padded.subarray(4,4+b.length));
 assert.equal(info.name,'hello.lua');assert.equal(info.generation,42);assert.equal(info.output,'Hello!');assert.equal(info.status,'Permission required');
 assert.deepEqual(scriptPermissions(info.caps),['Read microSD files','Receive / scan radios','Control LED (screen takeover blocked)']);
 assert.deepEqual(scriptPermissions(0),['No additional permissions']);
 assert.match(scriptPermissions(0x80000000)[0],/80000000/);
 b[0]=0;b[1]=0;b[2]=2;b[15]=1;assert.equal(parseScriptStatus(b).status,'Stopped');assert.match(parseScriptStatus(b).output,/earlier output omitted/);
});
test('script status rejects truncated, oversized and malformed snapshots',()=>{
 const original=snapshot();for(let i=0;i<original.length;i++)assert.throws(()=>parseScriptStatus(original.slice(0,i)));
 for(const [offset,value] of [[0,2],[1,2],[2,5],[11,64],[12,192],[15,2]]){const b=original.slice();b[offset]=value;assert.throws(()=>parseScriptStatus(b));}
 const b=new Uint8Array(16+2801);new DataView(b.buffer).setUint16(13,2801,true);assert.throws(()=>parseScriptStatus(b));
});
test('acknowledged cancellation keeps VM detail without presenting it as a failure',()=>{
 for(const message of ['InternalError: Script stopped','[string "test.lua"]:1: Script stopped']){
  const error=new TextEncoder().encode(message),data=new Uint8Array(16+error.length);
  data[2]=2;data[12]=error.length;data.set(error,16);
  const stopped=parseScriptStatus(data);assert.equal(stopped.status,'Stopped');assert.equal(stopped.detail,message);
  data[2]=1;assert.equal(parseScriptStatus(data).status,message);
 }
});
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf('async function readLuaStatus(background=false){'),end=source.indexOf("\nlink.addEventListener('disconnected'",start);
assert.ok(start>=0&&end>start);
for(const change of ['page','replacement','disconnect'])test(`script status ignores a late response after ${change}`,async()=>{
 let resolve;const old={classList:{remove(){},add(){}}},replacement={},nodes=new Map([['#lua-status',old]]);
 for(const id of ['lua-consent','lua-run','lua-stop','lua-allow','lua-deny'])nodes.set('#'+id,{});
 const context=vm.createContext({connectionEpoch:0,scriptStatusSequence:0,page:'scripts',link:{connected:true,command:()=>new Promise(r=>resolve=r)},$:id=>nodes.get(id),parseScriptStatus:()=>{throw Error('Retired response was parsed');}});
 vm.runInContext(source.slice(start,end),context);const pending=context.readLuaStatus();
 if(change==='page')context.page='wifi';else if(change==='replacement')nodes.set('#lua-status',replacement);else context.link.connected=false;
 const before=old.textContent;resolve(snapshot());await pending;assert.equal(old.textContent,before);assert.deepEqual(replacement,{});
});


test('failed interpreter refresh retires old consent and controls until a valid retry',async()=>{
 const nodes=new Map();for(const id of ['lua-status','lua-consent','lua-run','lua-stop','lua-allow','lua-deny','lua-output','lua-caps','lua-file'])nodes.set('#'+id,{dataset:{name:'hello.lua'},classList:{remove(){},add(){}},disabled:false});
 let fail=true;
 const context=vm.createContext({connectionEpoch:0,scriptStatusSequence:0,page:'scripts',scriptGeneration:1,link:{connected:true,command:async()=>{if(fail)throw Error('timeout');return snapshot();}},$:id=>nodes.get(id),parseScriptStatus,scriptPermissions});
 vm.runInContext(source.slice(start,end),context);
 await assert.rejects(context.readLuaStatus(),/timeout/);
 assert.equal(nodes.get('#lua-consent').hidden,true);assert.match(nodes.get('#lua-status').textContent,/unavailable/);
 for(const id of ['lua-run','lua-allow','lua-deny'])assert.equal(nodes.get('#'+id).disabled,true);
 assert.equal(nodes.get('#lua-stop').disabled,false);
 fail=false;await context.readLuaStatus();assert.equal(context.scriptGeneration,42);assert.equal(nodes.get('#lua-consent').hidden,false);assert.equal(nodes.get('#lua-allow').disabled,false);assert.equal(nodes.get('#lua-deny').disabled,false);assert.equal(nodes.get('#lua-run').disabled,true);assert.equal(nodes.get('#lua-stop').disabled,false);
});
