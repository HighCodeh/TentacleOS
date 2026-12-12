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
import {encodeSavedSignal} from '../src/subghz_config.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const retire=(ctx,kind,nodes)=>{
 if(kind==='reconnect')ctx.connectionEpoch++;
 if(kind==='navigation')ctx.page='home';
 if(kind==='disconnect')ctx.link.connected=false;
 if(kind==='replacement'){ctx.spectrumView={reset(){throw Error('New view reset');}};nodes.set('#spectrum-view',{hidden:true});}
};
for(const boundary of ['stop','start'])for(const kind of ['none','reconnect','navigation','disconnect','replacement'])test(`analyzer admission ${boundary}: ${kind}`,async()=>{
 const nodes=new Map(),calls=[];let release,resets=0;
 const get=id=>{if(!nodes.has(id))nodes.set(id,{hidden:true,value:id==='#subghz-frequency'?'433920000':'2000000'});return nodes.get(id);};
 const ctx=vm.createContext({page:'subghz',connectionEpoch:1,activeRadio:null,spectrumView:{reset(){resets++;}},$:get,Uint8Array,DataView,
  spectrumCommands:{category:9,start:6,stop:8},run:fn=>fn(),stopRadio:()=>boundary==='stop'?new Promise(resolve=>release=resolve):Promise.resolve(),
  link:{connected:true,command:async(...args)=>{calls.push(args);if(boundary==='start')await new Promise(resolve=>release=resolve);}}});
 vm.runInContext(source.slice(source.indexOf('    const analyzer=spectrumView'),source.indexOf("    document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('RF Audio'")),ctx);
 const originalPanel=get('#spectrum-view');const pending=get('#spectrum-start').onclick();await new Promise(setImmediate);
 retire(ctx,kind,nodes);release();await pending;
 assert.equal(calls.length,boundary==='stop'&&kind!=='none'?0:1);
 assert.equal(resets,kind==='none'?1:0);assert.equal(originalPanel.hidden,kind!=='none');
 assert.equal(ctx.activeRadio===null,kind!=='none');
 if(calls.length){const view=new DataView(calls[0][2].buffer);assert.equal(view.getUint32(0,true),433920000);assert.equal(view.getUint32(4,true),2000000);}
});
for(const kind of ['none','reconnect','navigation','disconnect','replacement'])test(`radio stop reply: ${kind}`,async()=>{
 let release,events=0;const operation=[9,8];
 const ctx=vm.createContext({page:'subghz',connectionEpoch:1,activeRadio:operation,isIrCapturing:false,radioResult:()=>events++,link:{connected:true,command:()=>new Promise(resolve=>release=resolve)}});
 vm.runInContext(source.slice(source.indexOf('async function stopRadio(){'),source.indexOf('\nfunction renderRadioTools')),ctx);
 const pending=ctx.stopRadio();
 if(kind==='replacement')ctx.activeRadio=[8,2];else retire(ctx,kind,new Map());
 const expected=ctx.activeRadio;release();await pending;
 assert.equal(ctx.activeRadio,kind==='none'?null:expected);assert.equal(events,kind==='none'?1:0);
});

for(const kind of ['reconnect','navigation','disconnect','replacement'])test(`analyzer status reply: ${kind}`,async()=>{
 let release,stops=0,events=0;const panel={textContent:'Current scan'};
 const ctx=vm.createContext({page:'subghz',connectionEpoch:1,activeRadio:[9,8],$:()=>panel,
  spectrumCommands:{category:9,stop:8,status:9},parseSpectrumStatus:()=>({error:0x107,polling:false}),
  stopRadio:async()=>stops++,radioResult:()=>events++,link:{connected:true,command:()=>new Promise(resolve=>release=resolve)}});
 vm.runInContext(source.slice(source.indexOf('async function readAnalyzerStatus(){'),source.indexOf('async function deleteSelectedSubGHz(){')),ctx);
 const pending=ctx.readAnalyzerStatus();
 if(kind==='replacement')ctx.activeRadio=[9,8];else retire(ctx,kind,new Map());
 release(new Uint8Array());await pending;
 assert.equal(stops,0);assert.equal(events,0);assert.equal(panel.textContent,'Current scan');
});

for(const boundary of ['stop','start','failure'])for(const kind of ['reconnect','navigation','disconnect','replacement'])test(`IR receive ${boundary}: ${kind}`,async()=>{
 const nodes=new Map();const get=id=>{if(!nodes.has(id))nodes.set(id,{value:'1'});return nodes.get(id);};
 let release,reject,events=0,commands=0;
 const ctx=vm.createContext({$:get,page:'infrared',connectionEpoch:1,isIrCapturing:false,activeRadio:null,lastIRFrame:null,lastIRRaw:null,Uint8Array,Number,run:fn=>fn(),radioResult:()=>events++,
 stopRadio:()=>boundary==='stop'?new Promise(resolve=>release=resolve):Promise.resolve(),
 link:{connected:true,command:()=>{commands++;return new Promise((resolve,fail)=>{release=resolve;reject=fail;});}}});
 const start=source.indexOf("  if($('#ir-read'))");
 vm.runInContext(source.slice(start,source.indexOf('\n\n}',start)),ctx);
 const pending=get('#ir-read').onclick();await new Promise(setImmediate);
 if(kind==='replacement')nodes.set('#ir-read',{});else retire(ctx,kind,nodes);
 const replacement=[9,3];ctx.activeRadio=replacement;ctx.isIrCapturing=true;
 if(boundary==='failure')reject(Error('Old acknowledgement lost'));else release();
 await pending;assert.equal(events,0);assert.equal(ctx.activeRadio,replacement);assert.equal(ctx.isIrCapturing,true);
 assert.equal(commands,boundary==='stop'?0:1);
});

for(const boundary of ['stop','start','failure'])for(const kind of ['none','reconnect','navigation','disconnect','replacement'])test(`Sub-GHz receive ${boundary}: ${kind}`,async()=>{
 const nodes=new Map(),calls=[],events=[];const get=id=>{if(!nodes.has(id))nodes.set(id,{value:'0',checked:false,textContent:'315 MHz'});return nodes.get(id);};
 let release,reject;
 const ctx=vm.createContext({$:get,page:'subghz',connectionEpoch:1,activeRadio:null,Uint8Array,Number,run:fn=>fn(),radioResult:text=>events.push(text),
 stopRadio:()=>boundary==='stop'?new Promise(resolve=>release=resolve):Promise.resolve(),
 link:{connected:true,command:(...args)=>{calls.push(args);return boundary==='stop'?Promise.resolve():new Promise((resolve,fail)=>{release=resolve;reject=fail;});}}});
 const start=source.indexOf("  if($('#subghz-read'))");
 vm.runInContext(source.slice(start,source.indexOf("  if($('#subghz-send'))",start)),ctx);
 const pending=get('#subghz-read').onclick();await new Promise(setImmediate);
 if(kind==='replacement')nodes.set('#subghz-read',{});else retire(ctx,kind,nodes);
 const replacement=[8,4];if(kind!=='none')ctx.activeRadio=replacement;
 if(boundary==='failure')reject(Error('Acknowledgement lost'));else release();
 if(kind==='none'&&boundary==='failure')await assert.rejects(pending,/Acknowledgement lost/);else await pending;
 assert.equal(events.length,kind==='none'&&boundary!=='failure'?1:0);
 if(kind!=='none')assert.equal(ctx.activeRadio,replacement);else assert.deepEqual(Array.from(ctx.activeRadio),[9,3]);
 assert.equal(calls.length,boundary==='stop'&&kind!=='none'?0:1);
});

for(const boundary of ['stop','send','failure'])for(const kind of ['none','reconnect','navigation','disconnect','replacement'])test(`saved signal send ${boundary}: ${kind}`,async()=>{
 const nodes=new Map(),calls=[],events=[];const get=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{name:'original.sub'}});return nodes.get(id);};
 let release,reject;
 const ctx=vm.createContext({$:get,page:'subghz',connectionEpoch:1,encodeSavedSignal,run:fn=>fn(),radioResult:text=>events.push(text),
 stopRadio:()=>boundary==='stop'?new Promise(resolve=>release=resolve):Promise.resolve(),
 link:{connected:true,command:(...args)=>{calls.push(args);return boundary==='stop'?Promise.resolve():new Promise((resolve,fail)=>{release=resolve;reject=fail;});}}});
 const start=source.indexOf("  if($('#subghz-send'))");
 vm.runInContext(source.slice(start,source.indexOf("  if($('#ir-read'))",start)),ctx);
 const pending=get('#subghz-send').onclick();await new Promise(setImmediate);
 get('#subghz-file').dataset.name='replacement.sub';
 if(kind==='replacement')nodes.set('#subghz-send',{});else retire(ctx,kind,nodes);
 if(boundary==='failure')reject(Error('Send failed'));else release();
 if(kind==='none'&&boundary==='failure')await assert.rejects(pending,/Send failed/);else await pending;
 assert.equal(events.length,kind==='none'&&boundary!=='failure'?1:0);
 assert.equal(calls.length,boundary==='stop'&&kind!=='none'?0:1);
 if(calls.length)assert.deepEqual(calls[0],[9,5,encodeSavedSignal({name:'original.sub',path:'/sdcard/subghz/original.sub'})]);
 if(events.length)assert.equal(events[0],'Queued original.sub');
});
