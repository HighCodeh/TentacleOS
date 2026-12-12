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
import {deleteSavedSignal} from '../src/subghz_config.mjs';
const file={name:'remote.sub',path:'/sdcard/subghz/remote.sub'};
test('saved deletion validates selection and checks idle TX before deleting basename',async()=>{
 const calls=[],link={command:async(cat,op,data)=>{calls.push([cat,op,data]);return new Uint8Array(5);}};
 await assert.rejects(deleteSavedSignal(link,{...file,path:'/sdcard/elsewhere/remote.sub'}));assert.equal(calls.length,0);
 await deleteSavedSignal(link,file);assert.deepEqual(calls.map(x=>x.slice(0,2)),[[9,0x10],[9,0x0a]]);assert.equal(new TextDecoder().decode(calls[1][2]),'remote');
});
test('busy, invalid and failed transmitter status never delete',async()=>{
 for(const response of [Uint8Array.of(1,0,0,0,0),new Uint8Array(4),Uint8Array.of(2,0,0,0,0),null]){
  let count=0;await assert.rejects(deleteSavedSignal({command:async()=>{count++;if(response===null)throw Error('Timeout');return response;}},file));assert.equal(count,1);
 }
});
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf('async function deleteSelectedSubGHz(){'),end=source.indexOf('function bindSubGHzHold(){',start);
assert.ok(start>=0&&end>start);
function fixture(){
 const nodes=new Map(),selected={dataset:{name:'remote.sub'},textContent:'remote.sub'},events=[];nodes.set('#subghz-file',selected);
 for(const id of ['subghz-send','subghz-hold','subghz-delete','subghz-info'])nodes.set('#'+id,{disabled:false});
 const context=vm.createContext({connectionEpoch:1,page:'subghz',link:{connected:true},$:id=>nodes.get(id),confirmAction:async()=>true,deleteSavedSignal:async()=>{},radioResult:text=>events.push(text)});
 vm.runInContext(source.slice(start,end),context);return {context,nodes,selected,events};
}
test('cancelled deletion sends nothing; failure retains selected file and send controls',async()=>{
 const f=fixture();let calls=0;f.context.deleteSavedSignal=async()=>{calls++;throw Error('No acknowledgement');};
 f.context.confirmAction=async()=>false;await f.context.deleteSelectedSubGHz();assert.equal(calls,0);
 f.context.confirmAction=async()=>true;await assert.rejects(f.context.deleteSelectedSubGHz(),/acknowledgement/);
 assert.equal(f.selected.dataset.name,'remote.sub');assert.equal(f.nodes.get('#subghz-send').disabled,false);assert.equal(f.events.length,0);
});
test('acknowledged deletion clears selection only in its originating connected page',async()=>{
 const f=fixture();await f.context.deleteSelectedSubGHz();assert.equal(f.selected.dataset.name,undefined);assert.equal(f.nodes.get('#subghz-send').disabled,true);assert.equal(f.nodes.get('#subghz-info').disabled,true);assert.deepEqual(f.events,['Deleted remote.sub']);
 for(const kind of ['page','connection','replacement']){
  const f=fixture();let resolve;f.context.deleteSavedSignal=()=>new Promise(r=>resolve=r);const pending=f.context.deleteSelectedSubGHz();await new Promise(setImmediate);
  if(kind==='page')f.context.page='wifi';else if(kind==='connection')f.context.link.connected=false;else f.nodes.set('#subghz-file',{});
  resolve();await pending;assert.equal(f.selected.dataset.name,'remote.sub');assert.equal(f.events.length,0);
 }
});

test('saved deletion cancels between transmitter status and mutation',async()=>{
 let cancelled=false,calls=0;
 await deleteSavedSignal({command:async()=>{calls++;cancelled=true;return new Uint8Array(5);}},file,()=>cancelled);
 assert.equal(calls,1);
});
for(const kind of ['page','epoch','selection'])test(`delete decision ignores retired ${kind}`,async()=>{
 const f=fixture();let release,calls=0;f.context.confirmAction=()=>new Promise(resolve=>release=resolve);f.context.deleteSavedSignal=async()=>calls++;
 const pending=f.context.deleteSelectedSubGHz();
 if(kind==='page')f.context.page='wifi';
 if(kind==='epoch')f.context.connectionEpoch++;
 if(kind==='selection')f.selected.dataset.name='other.sub';
 release(true);await pending;assert.equal(calls,0);assert.deepEqual(f.events,[]);
});
