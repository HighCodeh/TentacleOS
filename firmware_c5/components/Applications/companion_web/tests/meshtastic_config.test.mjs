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
import {parseLoRaStatus,parseMeshtasticOptions,parseMeshtasticChannel,encodeMeshtasticChannel} from '../src/lora.mjs';
test('Meshtastic catalog preserves native IDs and rejects incomplete or mismatched selections',()=>{
 const data=Uint8Array.of(0,1,2,0,2,85,83,1,2,66,82);
 assert.deepEqual(parseMeshtasticOptions(data,0),{selected:1,options:[{id:0,name:'US'},{id:1,name:'BR'}]});
 for(let i=0;i<data.length;i++)assert.throws(()=>parseMeshtasticOptions(data.slice(0,i),0));
 assert.throws(()=>parseMeshtasticOptions(data,1));
 const role=data.slice();role[0]=2;assert.equal(parseMeshtasticOptions(role,2).selected,1);assert.throws(()=>parseMeshtasticOptions(role,3));
 for(const [offset,value] of [[1,2],[2,0],[3,1],[4,0],[4,33],[7,0]]){const bad=data.slice();bad[offset]=value;assert.throws(()=>parseMeshtasticOptions(bad,0));}
 assert.throws(()=>parseMeshtasticOptions(Uint8Array.from([...data,0]),0));
});

test('Meshtastic form enables only complete catalogs and clears write admission after failed reload',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const $=key=>{if(!nodes.has(key))nodes.set(key,{disabled:false,isConnected:true,children:[],replaceChildren(){this.children=[];},append(child){this.children.push(child);}});return nodes.get(key);};
 let fail=false;const context=vm.createContext({connectionEpoch:0,page:'lora',$,parseMeshtasticOptions,Uint8Array,document:{createElement:()=>({})},link:{connected:true,command:async(cat,op,data)=>{assert.equal(cat,13);assert.equal(op,0x22);if(fail&&data[0]===1)throw new Error('radio stopped');return Uint8Array.of(data[0],0,1,0,2,85,83);}}});
 vm.runInContext(source.slice(source.indexOf('async function loadMeshtasticOptions(){'),source.indexOf('async function loadMeshConfig(){')),context);
 await context.loadMeshtasticOptions();assert.equal($('#mt-choice-0').children[0].textContent,'US');assert.equal($('#mt-save-0').disabled,false);assert.equal($('#mt-save-1').disabled,false);assert.equal($('#mt-save-2').disabled,false);
 fail=true;await assert.rejects(context.loadMeshtasticOptions(),/radio stopped/);assert.equal($('#mt-save-0').disabled,true);assert.equal($('#mt-save-1').disabled,true);assert.match($('#mt-status').textContent,/radio stopped/);
});


test('Meshtastic saved controls become unavailable when radio ownership ends',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const $=key=>{if(!nodes.has(key))nodes.set(key,{disabled:false,textContent:'',replaceChildren(){}});return nodes.get(key);};
 let protocol=1,owned=1,running=1;
 const context=vm.createContext({connectionEpoch:0,page:'lora',$,page:'lora',loraPositionEditor:null,meshcorePositionEditor:null,parseLoRaStatus,link:{connected:true,command:async()=>Uint8Array.of(protocol,owned,running,0,0,0,0,0,0,0,0,0,0,0)}});
 vm.runInContext(source.slice(source.indexOf('async function readLoRaStatus(){'),source.indexOf('async function loadLoRaNodes(){')),context);
 await context.readLoRaStatus();assert.equal($('#mt-reload').disabled,false);assert.equal($('#mc-channels-reload').disabled,true);
 protocol=0;owned=0;running=0;await context.readLoRaStatus();
 assert.equal($('#mt-reload').disabled,true);for(const kind of [0,1,2]){assert.equal($('#mt-choice-'+kind).disabled,true);assert.equal($('#mt-save-'+kind).disabled,true);}
 protocol=1;owned=1;running=1;await context.readLoRaStatus();assert.equal($('#mt-reload').disabled,false);assert.equal($('#mt-save-0').disabled,true);
 protocol=2;await context.readLoRaStatus();assert.equal($('#mt-reload').disabled,true);assert.equal($('#mc-channels-reload').disabled,false);
 owned=0;await context.readLoRaStatus();assert.equal($('#mc-channels-reload').disabled,true);
 owned=1;running=0;await context.readLoRaStatus();assert.equal($('#mc-channels-reload').disabled,true);
});


test('Meshtastic channel metadata is bounded and rename uses UTF-8 byte limits',()=>{
 const bytes=Uint8Array.of(2,1,2,42,4,3,2,1,3,97,98,99);
 assert.deepEqual(parseMeshtasticChannel(bytes,2),{index:2,used:true,role:'Secondary',hash:42,id:0x01020304,name:'abc'});
 for(let length=0;length<bytes.length;length++)assert.throws(()=>parseMeshtasticChannel(bytes.slice(0,length),2));
 assert.throws(()=>parseMeshtasticChannel(bytes,1));
 for(const [offset,value] of [[1,2],[2,3],[8,32]]){const bad=bytes.slice();bad[offset]=value;assert.throws(()=>parseMeshtasticChannel(bad,2));}
 assert.deepEqual(encodeMeshtasticChannel(2,null),Uint8Array.of(2,0));
 assert.deepEqual(encodeMeshtasticChannel(2,'abc'),Uint8Array.of(2,1,97,98,99));
 for(const text of ['', 'x'.repeat(32), 'é'.repeat(16), 'a\0b'])assert.throws(()=>encodeMeshtasticChannel(0,text));
 assert.equal(encodeMeshtasticChannel(7,'x'.repeat(31)).length,33);
 assert.throws(()=>encodeMeshtasticChannel(8,'test'));
});


test('Meshtastic channel screen reads bounded slots and exposes failed mutations',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const node=()=>({isConnected:true,children:[],replaceChildren(){this.children=[];},append(...items){this.children.push(...items);}});
 const $=key=>{if(!nodes.has(key))nodes.set(key,node());return nodes.get(key);};
 let fail=false,last,reads=0,detach=false;
 const context=vm.createContext({connectionEpoch:0,page:'lora',$,parseMeshtasticChannel,encodeMeshtasticChannel,Uint8Array,requestText:async()=> 'new name',confirmAction:async()=>true,run:fn=>{last=fn();last.catch(()=>{});},document:{createElement:node},link:{connected:true,command:async(cat,op,data)=>{
  assert.equal(cat,13);if(op===0x25){assert.deepEqual(Array.from(data),[0,1,...new TextEncoder().encode('new name')]);if(fail)throw new Error('NVS commit failed');return new Uint8Array();}
  assert.equal(op,0x24);assert.equal(data[0],reads++%8);if(detach)$('#mt-channels').isConnected=false;
  return Uint8Array.of(data[0],1,2,42,0,0,0,0,1,97);
 }}});
 vm.runInContext(source.slice(source.indexOf('async function loadMeshtasticChannels('),source.indexOf('async function loadMeshConfig(){')),context);
 await context.loadMeshtasticChannels();assert.equal(reads,8);assert.equal($('#mt-channels').children.length,8);
 fail=true;$('#mt-channels').children[0].children[2].onclick();await assert.rejects(last,/NVS commit failed/);assert.match($('#mt-channels-status').textContent,/NVS commit failed/);
 fail=false;$('#mt-channels').children[0].children[2].onclick();await last;assert.equal(reads,16);assert.equal($('#mt-channels-status').textContent,'Channel saved.');
 detach=true;await context.loadMeshtasticChannels();assert.equal($('#mt-channels').children.length,0);
});

test('MeshCore channel screen reads bounded slots and exposes failed mutations',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const node=()=>({isConnected:true,children:[],replaceChildren(){this.children=[];},append(...items){this.children.push(...items);}});
 const $=key=>{if(!nodes.has(key))nodes.set(key,node());return nodes.get(key);};
 let fail=false,last,reads=0,detach=false;
 const context=vm.createContext({connectionEpoch:0,page:'lora',$,parseMeshtasticChannel,encodeMeshtasticChannel,Uint8Array,requestText:async()=> 'new name',confirmAction:async()=>true,run:fn=>{last=fn();last.catch(()=>{});},document:{createElement:node},link:{connected:true,command:async(cat,op,data)=>{
  assert.equal(cat,13);if(op===0x27){assert.deepEqual(Array.from(data),[0,1,...new TextEncoder().encode('new name')]);if(fail)throw new Error('NVS commit failed');return new Uint8Array();}
  assert.equal(op,0x26);assert.equal(data[0],reads++%8);if(detach)$('#mc-channels').isConnected=false;
  return Uint8Array.of(data[0],1,2,42,0,0,0,0,1,97);
 }}});
 vm.runInContext(source.slice(source.indexOf('async function loadMeshtasticChannels('),source.indexOf('async function loadMeshConfig(){')),context);
 await context.loadMeshtasticChannels('mc');assert.equal(reads,8);assert.equal($('#mc-channels').children.length,8);
 fail=true;$('#mc-channels').children[0].children[2].onclick();await assert.rejects(last,/NVS commit failed/);assert.match($('#mc-channels-status').textContent,/NVS commit failed/);
 fail=false;$('#mc-channels').children[0].children[2].onclick();await last;assert.equal(reads,16);assert.equal($('#mc-channels-status').textContent,'Channel saved.');
 detach=true;await context.loadMeshtasticChannels('mc');assert.equal($('#mc-channels').children.length,0);
});

for(const mode of ['preferences','mt','mc'])for(const retirement of ['page','reconnect','replacement'])test(`${mode} stops multi-request reads after ${retirement} at every boundary`,async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 for(let boundary=0;boundary<(mode==='preferences'?3:8);boundary++){
  const nodes=new Map(),make=()=>({isConnected:true,children:[],replaceChildren(){this.children=[];},append(...items){this.children.push(...items);}});
  const $=key=>{if(!nodes.has(key))nodes.set(key,make());return nodes.get(key);};
  let calls=0,context;
  const key=mode==='preferences'?'#mt-status':`#${mode}-channels`;
  const link={connected:true,command:async(cat,op,data)=>{
   const index=calls++;
   if(index===boundary){
    if(retirement==='page')context.page='wifi';
    else if(retirement==='reconnect')context.connectionEpoch++;
    else nodes.set(key,make());
   }
   return mode==='preferences'?Uint8Array.of(data[0],0,1,0,2,85,83):Uint8Array.of(data[0],1,2,42,0,0,0,0,1,97);
  }};
  context=vm.createContext({$,link,page:'lora',connectionEpoch:0,parseMeshtasticOptions,parseMeshtasticChannel,Uint8Array,document:{createElement:make}});
  vm.runInContext(source.slice(source.indexOf('async function loadMeshtasticOptions(){'),source.indexOf('async function loadMeshConfig(){')),context);
  if(mode==='preferences')await context.loadMeshtasticOptions();else await context.loadMeshtasticChannels(mode);
  assert.equal(calls,boundary+1);
  if(mode==='preferences'){for(const kind of [0,1,2])assert.equal($('#mt-save-'+kind).disabled,true);}
  else assert.equal($(key).children.length,0);
 }
});

for(const [fn,key] of [['loadMeshConfig','#lora-frequency'],['readLoRaStatus','#lora-status'],['loadLoRaNodes','#lora-nodes']])for(const retirement of ['page','reconnect','replacement'])test(`${fn} ignores retired view after ${retirement}`,async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const $=key=>{if(!nodes.has(key))nodes.set(key,{value:'unchanged',textContent:'unchanged'});return nodes.get(key);};
 let resolve,parsed=0;
 const parse=()=>{parsed++;throw Error('Must not parse stale reply');};
 const context=vm.createContext({$,page:'lora',connectionEpoch:0,loraNodeOffset:0,Uint8Array,
  parseMeshConfig:parse,parseLoRaStatus:parse,parseLoRaNodes:parse,
  link:{connected:true,command:()=>new Promise(done=>resolve=done)}});
 vm.runInContext(source.slice(source.indexOf('async function loadMeshConfig(){'),source.indexOf('let scriptGeneration=')),context);
 const pending=context[fn](),old=$(key);
 if(retirement==='page')context.page='wifi';else if(retirement==='reconnect')context.connectionEpoch++;else nodes.set(key,{value:'replacement',textContent:'replacement'});
 resolve(new Uint8Array());await pending;assert.equal(parsed,0);assert.equal(old.value,'unchanged');assert.equal(old.textContent,'unchanged');
});
test('LoRa nodes ignores a previous directory offset reply',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');let resolve,parsed=0;const list={};
 const context=vm.createContext({$:()=>list,page:'lora',connectionEpoch:0,loraNodeOffset:0,Uint8Array,
 parseLoRaNodes:()=>{parsed++;throw Error('stale');},link:{connected:true,command:()=>new Promise(done=>resolve=done)}});
 vm.runInContext(source.slice(source.indexOf('async function loadLoRaNodes(){'),source.indexOf('let scriptGeneration=')),context);
 const pending=context.loadLoRaNodes();context.loraNodeOffset=8;resolve(new Uint8Array());await pending;assert.equal(parsed,0);
});

test('current LoRa radio configuration and empty node page still render',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const make=()=>({children:[],replaceChildren(){this.children=[];},append(item){this.children.push(item);}});
 const $=key=>{if(!nodes.has(key))nodes.set(key,make());return nodes.get(key);};
 const calls=[];const context=vm.createContext({$,page:'lora',connectionEpoch:0,loraNodeOffset:0,loraNodeHistory:[],Uint8Array,
 document:{createElement:make},parseMeshConfig:()=>({frequency:915000000,bandwidth:125,sf:7,cr:5,power:10}),
 parseLoRaNodes:()=>({total:0,nodes:[]}),link:{connected:true,command:async(cat,op)=>{calls.push([cat,op]);return new Uint8Array();}}});
 vm.runInContext(source.slice(source.indexOf('async function loadMeshConfig(){'),source.indexOf('let scriptGeneration=')),context);
 await context.loadMeshConfig();assert.equal($('#lora-frequency').value,915);assert.equal($('#lora-save').disabled,false);
 await context.loadLoRaNodes();assert.match($('#lora-nodes').children[0].textContent,/No nodes/);assert.equal($('#lora-nodes-next').disabled,true);
 assert.deepEqual(calls,[[13,0x20],[14,0x14]]);
});

for(const action of ['rename','disable'])for(const retirement of ['page','reconnect','rows','disconnect'])test(`channel ${action} decision retired by ${retirement}`,async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const node=()=>({isConnected:true,children:[],replaceChildren(){this.children=[];},append(...items){this.children.push(...items);}});
 const $=key=>{if(!nodes.has(key))nodes.set(key,node());return nodes.get(key);};
 let pending,release,writes=0;
 const decision=()=>new Promise(resolve=>release=resolve);
 const context=vm.createContext({connectionEpoch:0,page:'lora',$,parseMeshtasticChannel,encodeMeshtasticChannel,Uint8Array,requestText:decision,confirmAction:decision,run:fn=>pending=fn(),document:{createElement:node},link:{connected:true,command:async(cat,op,data)=>{
  if(op===0x25){writes++;return new Uint8Array();}
  return Uint8Array.of(data[0],1,2,42,0,0,0,0,1,97);
 }}});
 vm.runInContext(source.slice(source.indexOf('async function loadMeshtasticChannels('),source.indexOf('async function loadMeshConfig(){')),context);
 await context.loadMeshtasticChannels();$('#mt-channels').children[0].children[action==='rename'?2:3].onclick();
 assert.equal(typeof release,'function');
 if(retirement==='page')context.page='home';
 if(retirement==='reconnect')context.connectionEpoch++;
 if(retirement==='rows')$('#mt-channels').replaceChildren();
 if(retirement==='disconnect')context.link.connected=false;
 release(action==='rename'?'new':true);await pending;assert.equal(writes,0);
});
