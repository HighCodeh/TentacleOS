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
for(const workflow of ['universal-load','burst-load','universal-send','burst-send'])for(const retirement of ['reconnect','disconnect','navigation','replacement'])test(`IR sequence ${workflow}: ${retirement}`,async()=>{
 class Element{constructor(){this.children=[];this.value='tv';}append(node){this.children.push(node);}replaceChildren(){this.children=[];}}
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,new Element());return nodes.get(id);};
 const listeners=new Set(),events={addEventListener:(_,fn)=>listeners.add(fn),removeEventListener:(_,fn)=>listeners.delete(fn)};
 let pending,release,cancelled;let delay=false;
 const wait=async check=>{cancelled=check;if(delay)await new Promise(resolve=>release=resolve);};
 const groups=[{name:'Power',indices:[0,1]}],files=[{name:'remote.ir'}];
 const ctx=vm.createContext({$,page:'infrared',connectionEpoch:1,irLink:{},run:fn=>pending=fn(),stopRadio:async()=>{},panel:()=>'',
 document:{...events,querySelector:()=>({insertAdjacentHTML(){}}),createElement:()=>new Element()},window:events,link:{...events,connected:true},
 loadUniversal:async(link,path,check)=>{await wait(check);return groups;},loadBurst:async(link,check)=>{await wait(check);return {files};},
 sendUniversal:async(link,indices,opts)=>{await wait(opts.cancelled);opts.progress(1,2);return {sent:1,cancelled:opts.cancelled()};},
 sendBurst:async(link,rows,opts)=>{await wait(opts.cancelled);opts.progress(1,1,'remote.ir');return {sent:1,cancelled:opts.cancelled()};}});
 const start=source.indexOf('  const universalControl=');
 vm.runInContext(source.slice(start,source.indexOf("  document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Saved signal names'",start)),ctx);
 const universal=workflow.startsWith('universal'),sending=workflow.endsWith('send');
 const load=$(universal?'#ir-universal-load':'#ir-burst-load');
 if(sending){load.onclick();await pending;}
 delay=true;
 if(!sending)load.onclick();else if(universal)$('#ir-universal-keys').children[0].onclick();else $('#ir-burst-send').onclick();
 await new Promise(setImmediate);assert.equal(typeof release,'function');
 const status=$(universal?'#ir-universal-status':'#ir-burst-status'),before=status.textContent;
 if(retirement==='reconnect')ctx.connectionEpoch++;
 if(retirement==='disconnect')ctx.link.connected=false;
 if(retirement==='navigation')ctx.page='home';
 if(retirement==='replacement')nodes.set('#ir-universal-stop',new Element());
 assert.equal(cancelled(),true);release();await pending;
 assert.equal(status.textContent,before);assert.equal(listeners.size,0);
});

for(const [workflow,boundary] of [['browse','picker'],['browse','open'],['browse','list'],['rename','picker'],['rename','name'],['rename','stop'],['rename','write'],['repeat','stop'],['repeat','send'],['saved','stop'],['saved','send']])test(`IR file retirement ${workflow}: ${boundary}`,async()=>{
 class Element{constructor(){this.children=[];}append(...nodes){this.children.push(...nodes);}replaceChildren(){this.children=[];}}
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,new Element());return nodes.get(id);};
 let current=true,release,pending,gate=false;const commands=[],reports=[];
 const hold=async stage=>{if(gate&&stage===boundary)await new Promise(resolve=>release=resolve);};
 const ctx=vm.createContext({$,universalCurrent:()=>current,run:fn=>pending=fn(),burstFiles:[],lastIRFrame:Uint8Array.of(1),lastIRRaw:null,offset:0,history:[],busy:false,Uint8Array,
 document:{createElement:()=>new Element()},requestText:async()=>{await hold('name');return 'new';},encodeIrRename:()=>Uint8Array.of(1),encode:()=>Uint8Array.of(1),record:text=>reports.push(text),radioResult:text=>reports.push(text),
 pickFile:async()=>{await hold('picker');return {name:'remote.ir',path:'/sdcard/ir/remote.ir'};},stopRadio:async()=>{commands.push('stop');await hold('stop');},
 commandIr:async()=>{commands.push('send');await hold('send');},parseIrLibrary:()=>({total:1,rows:[{name:'Power',index:0,raw:false,protocol:'NEC',address:1,command:2}]}),
 link:{command:async(c,op)=>{const stage=op===0x20?'open':op===0x21?'list':'write';commands.push(stage);await hold(stage);return new Uint8Array();}}});
 const start=source.indexOf("  $('#ir-rename').onclick=");
 vm.runInContext(source.slice(start,source.indexOf("  $('#ir-save').onclick=",start)),ctx);
 if(workflow==='saved')await ctx.load();
 gate=true;
 if(workflow==='saved')$('#ir-buttons').children[0].onclick();else $('#ir-'+({browse:'browse',rename:'rename',repeat:'repeat'}[workflow])).onclick();
 await new Promise(setImmediate);assert.equal(typeof release,'function');
 const before=commands.length;current=false;release();await pending;
 assert.equal(commands.length,before);assert.equal(reports.length,0);
});

for(const outcome of ['success','stat-retired','upload-retired','failure','decline'])test(`IR save: ${outcome}`,async()=>{
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 let current=true,pending,uploads=0;const reports=[];
 const ctx=vm.createContext({$,universalCurrent:()=>current,lastIRFrame:Uint8Array.of(1),lastIRRaw:null,requestText:async()=> 'signal',confirmAction:async()=>false,run:fn=>pending=fn(),
 Blob,encode:()=>new Uint8Array(),serializeIrCapture:()=> 'captured',record:text=>reports.push(text),notify:text=>reports.push(text),
 link:{command:async()=>{if(outcome==='stat-retired')current=false;return Uint8Array.of(outcome==='decline'?1:0,0,0,0,0,0);}},
 uploadFile:async(link,path,file,progress,cancelled)=>{uploads++;assert.equal(path,'/sdcard/ir/signal.ir');assert.equal(await file.text(),'captured');progress(8,8);if(outcome==='upload-retired'){current=false;assert.equal(cancelled(),true);}if(outcome==='failure')throw Error('Write failed');}});
 const start=source.indexOf("  $('#ir-save').onclick=");
 vm.runInContext(source.slice(start,source.indexOf('\n}\nfunction renderCaptures',start)),ctx);
 $('#ir-save').onclick();
 if(outcome==='failure')await assert.rejects(pending,/Write failed/);else await pending;
 assert.equal(uploads,['stat-retired','decline'].includes(outcome)?0:1);
 assert.equal(reports.length,outcome==='success'?2:0);
 if(outcome==='success')assert.equal($('#ir-save-status').textContent,'Saved signal.ir');
 if(outcome==='failure')assert.match($('#ir-save-status').textContent,/Save failed/);
 if(outcome==='decline')assert.match($('#ir-save-status').textContent,/existing file kept/);
});

for(const boundary of ['name','overwrite'])test(`IR save ignores retired ${boundary} decision`,async()=>{
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 let current=true,pending,release,uploads=0,commands=0;
 const decision=async stage=>{if(stage===boundary)await new Promise(resolve=>release=resolve);return stage==='name'?'signal':true;};
 const ctx=vm.createContext({$,universalCurrent:()=>current,lastIRFrame:Uint8Array.of(1),lastIRRaw:null,
 requestText:()=>decision('name'),confirmAction:()=>decision('overwrite'),run:fn=>pending=fn(),
 Blob,encode:()=>new Uint8Array(),serializeIrCapture:()=> 'captured',record:()=>assert.fail('stale report'),notify:()=>assert.fail('stale notification'),
 link:{command:async()=>{commands++;return Uint8Array.of(1,0,0,0,0,0);}},uploadFile:async()=>{uploads++;}});
 const start=source.indexOf("  $('#ir-save').onclick=");
 vm.runInContext(source.slice(start,source.indexOf('\n}\nfunction renderCaptures',start)),ctx);
 $('#ir-save').onclick();await new Promise(setImmediate);
 assert.equal(typeof release,'function');const before=commands;current=false;release();await pending;
 assert.equal(commands,before);assert.equal(uploads,0);
});
