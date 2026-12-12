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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import {loadUniversal,sendUniversal} from '../src/ir_universal.mjs';
function page(total,offset,names){
 const bytes=new Uint8Array(3+names.reduce((size,name)=>size+17+name.length,0)),view=new DataView(bytes.buffer);
 view.setUint16(0,total,true);bytes[2]=names.length;let cursor=3;
 for(const [i,name] of names.entries()){view.setUint16(cursor,offset+i,true);bytes[cursor+3]=1;bytes[cursor+16]=name.length;bytes.set(new TextEncoder().encode(name),cursor+17);cursor+=17+name.length;}
 return bytes;
}
test('universal remote groups case-insensitive names across native pages',async()=>{
 const calls=[];const link={command:async(...args)=>{calls.push(args);return args[1]===0x20?Uint8Array.of(3,0):calls.length===2?page(3,0,['Power','Mute']):page(3,2,['POWER']);}};
 const groups=await loadUniversal(link,'/assets/ir/tv.ir');
 assert.deepEqual(groups,[{name:'Power',indices:[0,2]},{name:'Mute',indices:[1]}]);
 assert.deepEqual([...calls[2][2]],[2,0]);
 await assert.rejects(loadUniversal(link,'/sdcard/ir/../tv.ir'),/path/);
});
test('universal catalog rejects changed, empty, noncontiguous and excessive button pages',async()=>{
 for(const bytes of [page(2,0,['Power']),page(1,0,[]),page(2,1,['Power'])]){
  await assert.rejects(loadUniversal({command:async(c,op)=>op===0x20?Uint8Array.of(1,0):bytes},'/sdcard/ir/audio.ir'));
 }
 let offset=0;
 await assert.rejects(loadUniversal({command:async(c,op)=>{if(op===0x20)return Uint8Array.of(65,0);const names=Array.from({length:Math.min(32,65-offset)},(_,i)=>'Key'+(offset+i));const bytes=page(65,offset,names);offset+=names.length;return bytes;}},'/assets/ir/tv.ir'),/Too many/);
});
test('universal send waits for each acknowledgement, cancels and never retries failures',async()=>{
 let cancel=false;const calls=[],pauses=[],updates=[];
 const result=await sendUniversal({command:async(c,op,data)=>{calls.push([c,op,[...data]]);}},[0,257,4],{
 cancelled:()=>cancel,progress:(sent,total)=>{updates.push([sent,total]);if(sent===2)cancel=true;},wait:async ms=>pauses.push(ms)});
 assert.deepEqual(result,{sent:2,cancelled:true});assert.deepEqual(calls,[[8,0x22,[0,0]],[8,0x22,[1,1]]]);assert.deepEqual(pauses,[90]);assert.deepEqual(updates,[[1,3],[2,3]]);
 let attempts=0;await assert.rejects(sendUniversal({command:async()=>{attempts++;throw new Error('TX failed');}},[1,2]),/TX failed/);assert.equal(attempts,1);
 let resolved;const pending=sendUniversal({command:()=>new Promise(resolve=>{resolved=resolve;})},[1,2],{cancelled:()=>cancel});
 // Already cancelled means no transfer starts.
 assert.deepEqual(await pending,{sent:0,cancelled:true});assert.equal(resolved,undefined);
});
test('cancel while a transmission is pending drains it before returning',async()=>{
 let cancel=false,release,finished=false,calls=0;
 const pending=sendUniversal({command:async()=>{calls++;await new Promise(resolve=>{release=resolve;});}},[1,2],{cancelled:()=>cancel}).then(result=>{finished=true;return result;});
 cancel=true;await Promise.resolve();assert.equal(finished,false);release();
 assert.deepEqual(await pending,{sent:1,cancelled:true});assert.equal(calls,1);
});

test('actual universal controls clear old selections and keep Stop usable during send',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 class Element{constructor(){this.children=[];}replaceChildren(){this.children=[];}append(child){this.children.push(child);}}
 const nodes=new Map(),$=key=>{if(!nodes.has(key))nodes.set(key,new Element());return nodes.get(key);};
 $('#ir-universal-source').value='/assets/ir';$('#ir-universal-device').value='tv';
 const listeners=new Map();const events={addEventListener:(type,fn)=>listeners.set(type,fn),removeEventListener:type=>listeners.delete(type)};
 let release,stops=0,requests=0,started;const entered=new Promise(resolve=>{started=resolve;});
 const context=vm.createContext({$,page:'infrared',connectionEpoch:1,lastIRFrame:null,lastIRRaw:null,acBrands:[],acModes:[],acFans:[],window:events,document:{...events,hidden:false,querySelector:()=>({insertAdjacentHTML(){}}),createElement:()=>new Element()},
  panel:()=>'',run:fn=>fn(),stopRadio:async()=>stops++,link:{...events,connected:true,command:async()=>{requests++;started();await new Promise(resolve=>{release=resolve;});}},
  loadUniversal:async(link,path)=>{assert.equal(path,'/assets/ir/tv.ir');return [{name:'Power',indices:[0,1]}];},sendUniversal});
 vm.runInContext(source.slice(source.indexOf('async function commandIr('),source.indexOf('function bindInfrared(){')),context);
 vm.runInContext(source.slice(source.indexOf('function bindInfrared(){'),source.indexOf('function renderCaptures(){')),context);
 context.bindInfrared();$('#ir-buttons').append(new Element());await $('#ir-universal-load').onclick();
 assert.equal($('#ir-buttons').children.length,0);assert.equal($('#ir-universal-stop').disabled,true);assert.equal(listeners.size,0);
 const pending=$('#ir-universal-keys').children[0].onclick();await entered;
 assert.equal($('#ir-universal-stop').disabled,false);assert.equal(requests,1);
 $('#ir-universal-stop').onclick();release();await pending;
 assert.equal(requests,1);assert.equal(stops,2);assert.equal($('#ir-universal-stop').disabled,true);
 assert.match($('#ir-universal-status').textContent,/Stopped · 1\/2/);assert.equal(listeners.size,0);
});
