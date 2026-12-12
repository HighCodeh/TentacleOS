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
import {parseSubGHzConfig,encodeSubGHzFrequency,encodeSubGHzThreshold,subGHzFieldText} from '../src/subghz_config.mjs';
function snapshot(){const data=new Uint8Array(30),view=new DataView(data.buffer);data.set([1,2,1,5]);view.setUint32(4,315000000,true);view.setInt16(8,-90,true);[650000,4800,5000,3,1].forEach((value,index)=>view.setUint32(10+4*index,value,true));return data;}
test('radio snapshot validates wire version, size, carrier, gain and RSSI',()=>{
 const data=snapshot(),config=parseSubGHzConfig(data);assert.equal(config.frequency,315000000);assert.equal(config.custom,true);assert.equal(config.threshold,-90);assert.equal(subGHzFieldText(config,0),'650.00 kHz');assert.equal(subGHzFieldText(config,3),'−7.4 dB');
 for(let length=0;length<data.length;length++)assert.throws(()=>parseSubGHzConfig(data.slice(0,length)));
 for(const [offset,value] of [[0,2],[1,0],[1,7],[2,4],[3,6],[22,8],[26,4]]){const bad=data.slice();bad[offset]=value;assert.throws(()=>parseSubGHzConfig(bad));}
 const bad=data.slice();new DataView(bad.buffer).setUint32(4,100000000,true);assert.throws(()=>parseSubGHzConfig(bad));
 assert.throws(()=>parseSubGHzConfig(Uint8Array.from([...data,0])));
 assert.deepEqual(Array.from(encodeSubGHzFrequency(0)),[0,0,0,0,0]);assert.equal(new DataView(encodeSubGHzFrequency(315000000).buffer).getUint32(1,true),315000000);
 for(const value of [-1,NaN,1.5,0x100000000])assert.throws(()=>encodeSubGHzFrequency(value));
 for(const value of [-127,-120,-20])assert.equal(new DataView(encodeSubGHzThreshold(value).buffer).getInt16(1,true),value);
 for(const value of [-128,-121,-19,0,NaN,-20.5])assert.throws(()=>encodeSubGHzThreshold(value));
});
test('radio UI restores authoritative settings after a failed save without resubmitting',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),status={isConnected:true,textContent:''};let saves=0,reads=0,fail=false,applied=[];
 const context=vm.createContext({connectionEpoch:1,page:'subghz',$:()=>status,parseSubGHzConfig,applySubGHzSettings:config=>applied.push(config),link:{connected:true,command:async(cat,op)=>{assert.equal(cat,9);if(op===0x14){saves++;if(fail)throw new Error('Busy');}else{assert.equal(op,0x13);reads++;}return snapshot();}}});
 vm.runInContext(source.slice(source.indexOf('async function loadSubGHzSettings(){'),source.indexOf('function renderLoRa(){')),context);
 await context.loadSubGHzSettings();assert.equal(reads,1);assert.equal(applied.length,1);
 await context.saveSubGHzSettings(Uint8Array.of(3));assert.equal(saves,1);assert.equal(applied.length,2);
 fail=true;await assert.rejects(context.saveSubGHzSettings(Uint8Array.of(3)),/Busy/);assert.equal(saves,2);assert.equal(reads,2);assert.match(status.textContent,/not confirmed/);assert.equal(applied.length,3);
 status.isConnected=false;await context.loadSubGHzSettings();assert.equal(applied.length,3);
});


test('saved replay validates the native basename limit in bytes and exact library root',async()=>{
 const {encodeSavedSignal,savedSignalUnavailable}=await import('../src/subghz_config.mjs');
 const file=name=>({name,path:'/sdcard/subghz/'+name});
 assert.equal(new TextDecoder().decode(encodeSavedSignal(file('á'.repeat(19)+'x.sub'))),'á'.repeat(19)+'x');
 for(const name of ['á'.repeat(20)+'.sub','.hidden.sub','a..b.sub','a\\b.sub','a/b.sub','a\0b.sub','.sub','test.txt'])assert.throws(()=>encodeSavedSignal(file(name)));
 assert.throws(()=>encodeSavedSignal({...file('test.sub'),path:'/sdcard/subghz/nested/test.sub'}));
 assert.match(savedSignalUnavailable({...file('nested'),directory:true}),/directly/);
 assert.equal(savedSignalUnavailable(file('test.SUB')),'');
});

for(const operation of ['load','save'])for(const retirement of ['disconnect','navigation','replacement','reconnect']) {
 test(`radio ${operation} ignores a late reply after ${retirement}`,async()=>{
  let resolve;
  const reply=new Promise(done=>{resolve=done;});
  const original={isConnected:true,textContent:'before'};let visible=original,applied=0,calls=0;
  const context=vm.createContext({connectionEpoch:1,page:'subghz',$:()=>visible,parseSubGHzConfig,
   applySubGHzSettings:()=>applied++,link:{connected:true,command:()=>{calls++;return reply;}}});
  const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
  vm.runInContext(source.slice(source.indexOf('async function loadSubGHzSettings(){'),source.indexOf('function renderLoRa(){')),context);
  const work=operation==='load'?context.loadSubGHzSettings():context.saveSubGHzSettings(Uint8Array.of(3));
  if(retirement==='reconnect')context.connectionEpoch++;
  if(retirement==='disconnect')context.link.connected=false;
  if(retirement==='navigation')context.page='wifi';
  if(retirement==='replacement')visible={isConnected:true,textContent:'new panel'};
  resolve(snapshot());await work;
  assert.equal(applied,0);assert.equal(calls,1);
  if(retirement==='replacement')assert.equal(visible.textContent,'new panel');
 });
}
test('failed radio save does not refresh settings after disconnect',async()=>{
 let reject;
 const reply=new Promise((_,fail)=>{reject=fail;});let calls=0;
 const status={isConnected:true,textContent:'unchanged'};
 const context=vm.createContext({connectionEpoch:1,page:'subghz',$:()=>status,parseSubGHzConfig,
  applySubGHzSettings:()=>assert.fail('retired settings'),link:{connected:true,command:()=>{calls++;return reply;}}});
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 vm.runInContext(source.slice(source.indexOf('async function loadSubGHzSettings(){'),source.indexOf('function renderLoRa(){')),context);
 const work=context.saveSubGHzSettings(Uint8Array.of(3));
 context.link.connected=false;reject(Error('Connection lost'));
 await work;
 assert.equal(calls,1);assert.equal(status.textContent,'unchanged');
});
test('radio recovery does not repaint a replacement panel after refresh',async()=>{
 let resolve,started;
 const refreshing=new Promise(done=>{started=done;});
 const reply=new Promise(done=>{resolve=done;});let calls=0,applied=0;
 const original={isConnected:true,textContent:'before'};let visible=original;
 const context=vm.createContext({connectionEpoch:1,page:'subghz',$:()=>visible,parseSubGHzConfig,
  applySubGHzSettings:()=>applied++,link:{connected:true,command:async()=>{if(++calls===1)throw Error('Busy');started();return reply;}}});
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 vm.runInContext(source.slice(source.indexOf('async function loadSubGHzSettings(){'),source.indexOf('function renderLoRa(){')),context);
 const work=context.saveSubGHzSettings(Uint8Array.of(3));
 await refreshing;assert.equal(calls,2);
 visible={isConnected:true,textContent:'new panel'};resolve(snapshot());
 await work;
 assert.equal(applied,0);assert.equal(visible.textContent,'new panel');
 assert.equal(original.textContent,'Reading current radio settings…');
});

for(const operation of ['load','save'])test(`retired radio ${operation} error cannot affect a reconnected panel`,async()=>{
 let reject,calls=0;const status={isConnected:true,textContent:'before'};
 const context=vm.createContext({connectionEpoch:1,page:'subghz',$:()=>status,parseSubGHzConfig,
  applySubGHzSettings:()=>assert.fail('retired settings'),link:{connected:true,command:()=>{calls++;return new Promise((_,fail)=>reject=fail);}}});
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 vm.runInContext(source.slice(source.indexOf('async function loadSubGHzSettings(){'),source.indexOf('function renderLoRa(){')),context);
 const pending=operation==='load'?context.loadSubGHzSettings():context.saveSubGHzSettings(Uint8Array.of(3));
 context.connectionEpoch++;status.textContent='new session';reject(Error('old timeout'));await pending;
 assert.equal(status.textContent,'new session');assert.equal(calls,1);
});
