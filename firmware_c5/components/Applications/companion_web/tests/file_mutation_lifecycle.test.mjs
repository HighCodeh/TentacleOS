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
for(const operation of ['upload','mkdir'])for(const retire of ['none','reconnect','navigation','replacement','folder'])for(const failure of [false,true])test(`${operation} response lifetime: ${retire}, failure=${failure}`,async()=>{
 const nodes=new Map(),calls=[],events=[];let accept,reject,pending,transfers=0,refreshes=0;
 const get=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/sdcard/a',filePages:[],fileOffset:0,busy:false,
  $:get,panel:()=>'',encode:value=>value,cancelTransfer:false,
  link:{connected:false,command:(_,op,path)=>{calls.push([op,path]);return new Promise((yes,no)=>{accept=yes;reject=no;});}},
  run:work=>{pending=work();pending.catch(()=>{});},requestText:async()=> 'new-folder',confirmAction:async()=>true,
  transfer:work=>work(),uploadFile:async()=>{transfers++;},transferProgress(){},
  record:value=>events.push(value),notify:value=>events.push(value),loadFiles:async()=>{refreshes++;}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;
 if(operation==='upload')get('#upload-input').onchange({target:{files:[{name:'test.txt',size:12}]}});
 else get('#file-mkdir').onclick();
 await new Promise(resolve=>setImmediate(resolve));
 assert.equal(calls.length,1);
 if(retire==='reconnect')ctx.connectionEpoch++;
 if(retire==='navigation')ctx.page='home';
 if(retire==='replacement')nodes.set('#file-path',{});
 if(retire==='folder')ctx.filePath='/sdcard/b';
 if(failure)reject(Error('Late I/O failure'));else accept(new Uint8Array(6));
 if(failure&&retire==='none')await assert.rejects(pending,/Late I\/O failure/);else await pending;
 assert.equal(transfers,operation==='upload'&&retire==='none'&&!failure?1:0);
 assert.equal(refreshes,retire==='none'&&!failure?1:0);
 if(retire!=='none'||failure)assert.deepEqual(events,[]);
 assert.equal(calls[0][1],operation==='upload'?'/sdcard/a/test.txt':'/sdcard/a/new-folder');
});

for(const retire of [false,true])test(`volume buttons use current panel and reset pages, retired=${retire}`,()=>{
 const nodes=new Map(),folders=[];const get=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/assets/config',filePages:[0],fileOffset:16,busy:false,
  $:get,panel:()=>'',link:{connected:false},run:work=>work(),loadFiles:()=>{folders.push(get('#file-path').value);ctx.filePath=get('#file-path').value;}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;if(retire)ctx.connectionEpoch++;
 get('#file-up').onclick();get('#file-up').onclick();get('#file-sd').onclick();get('#file-assets').onclick();
 assert.deepEqual(folders,retire?[]:['/assets','/assets','/sdcard','/assets']);
 assert.equal(ctx.fileOffset,retire?16:0);assert.equal(ctx.filePages.length,retire?1:0);
});
for(const operation of ['upload','mkdir'])test(`flash asset ${operation} cannot be invoked programmatically`,()=>{
 const nodes=new Map();let requests=0;const get=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/assets/config',busy:false,$:get,panel:()=>'',link:{connected:false},
  run:()=>{requests++;},prompt:()=>{throw Error('asset mutation prompt');}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;
 if(operation==='upload')get('#upload-input').onchange({target:{files:[{name:'test.txt'}]}});else get('#file-mkdir').onclick();
 assert.equal(requests,0);
});


for(const control of ['file-previous','file-upload','transfer-cancel'])for(const retire of ['none','navigation','reconnect','replacement','disconnect','busy'])test(`file toolbar ${control} lifetime: ${retire}`,()=>{
 const nodes=new Map();let refreshes=0,pickers=0;const get=id=>{if(!nodes.has(id))nodes.set(id,{click(){pickers++;}});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/sdcard',filePages:[0],fileOffset:16,busy:false,cancelTransfer:false,
  $:get,panel:()=>'',link:{connected:false},run:work=>work(),loadFiles:()=>{refreshes++;}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;const handler=get('#'+control).onclick;
 if(retire==='navigation')ctx.page='player';
 if(retire==='reconnect')ctx.connectionEpoch++;
 if(retire==='replacement')nodes.set('#file-path',{});
 if(retire==='disconnect')ctx.link.connected=false;
 if(retire==='busy')ctx.busy=true;
 handler();
 const allowed=retire==='none'||retire==='busy'&&control==='transfer-cancel';
 assert.equal(refreshes,allowed&&control==='file-previous'?1:0);
 assert.equal(pickers,allowed&&control==='file-upload'?1:0);
 assert.equal(ctx.cancelTransfer,allowed&&control==='transfer-cancel');
 assert.equal(ctx.fileOffset,allowed&&control==='file-previous'?0:16);
 assert.equal(ctx.filePages.length,allowed&&control==='file-previous'?0:1);
});

test('read-only assets do not open the upload picker',()=>{
 const nodes=new Map();const get=id=>{if(!nodes.has(id))nodes.set(id,{click(){throw Error('unexpected picker');}});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/assets',busy:false,$:get,panel:()=>'',link:{connected:false}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;get('#file-upload').onclick();
});


for(const retire of ['none','navigation','reconnect','replacement','disconnect'])test('grid view is presentation-only and scoped to panel: '+retire,()=>{
 const nodes=new Map();const get=id=>{if(!nodes.has(id))nodes.set(id,{className:''});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/sdcard',fileOffset:16,filePages:[0],busy:true,$:get,panel:()=>'',link:{connected:false},run(){throw Error('view switch must not request device data');}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;get('#file-results').className='empty';
 if(retire==='navigation')ctx.page='player';
 if(retire==='reconnect')ctx.connectionEpoch++;
 if(retire==='replacement')nodes.set('#file-path',{});
 if(retire==='disconnect')ctx.link.connected=false;
 get('#file-grid').checked=true;get('#file-grid').onchange();
 assert.equal(get('#file-results').className,retire==='none'?'empty file-grid':'empty');
 get('#file-grid').checked=false;get('#file-grid').onchange();assert.equal(get('#file-results').className,'empty');
 assert.equal(ctx.fileOffset,16);assert.equal(ctx.filePages.length,1);
});

for(const retire of ['none','navigation','reconnect','disconnect','folder'])test('new folder rejects a stale name decision: '+retire,async()=>{
 const nodes=new Map(),writes=[];let decide,pending;
 const get=id=>{if(!nodes.has(id))nodes.set(id,{});return nodes.get(id);};
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,filePath:'/sdcard/a',filePages:[],fileOffset:0,busy:false,
  $:get,panel:()=>'',encode:value=>value,link:{connected:false,command:async(_,op,path)=>writes.push([op,path])},
  requestText:()=>new Promise(resolve=>decide=resolve),run:work=>pending=work(),record(){},notify(){},loadFiles:async()=>{}});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),ctx);
 ctx.renderFiles();ctx.link.connected=true;get('#file-mkdir').onclick();assert.equal(writes.length,0);
 if(retire==='navigation')ctx.page='home';
 if(retire==='reconnect')ctx.connectionEpoch++;
 if(retire==='disconnect')ctx.link.connected=false;
 if(retire==='folder')ctx.filePath='/sdcard/b';
 decide('scratch');await pending;
 assert.deepEqual(writes,retire==='none'?[[0x45,'/sdcard/a/scratch']]:[]);
});
