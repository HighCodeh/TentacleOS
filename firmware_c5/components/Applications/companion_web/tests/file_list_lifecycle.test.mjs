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
import {rfidFileListHint,rfidFileRequest} from '../src/rfid_native.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
for(const mode of ['archive','library','other','busy','retired','renamed','room'])
test('Files explains unrepresentable RFID names only on the affected page '+mode,async()=>{
 const folder=mode==='other'?'/sdcard/lfrfid2':mode==='library'?'/sdcard/RFID/Box':'/sdcard/LfRFID/Café';
 const offset=mode==='library'?0:12;
 const previous={},next={onclick:()=>{}},target={textContent:'prior'},field={value:folder};
 const nodes=new Map([['#file-path',field],['#file-results',target],['#file-next',next],['#file-previous',previous]]);
 const reason=Object.assign(new Error('Refused'),{deviceStatus:mode==='busy'?1:mode==='room'?4:3});
 let calls=0;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:offset,filePages:offset?[0]:[],
  filePath:folder,$:id=>nodes.get(id),link:{connected:true},rfidFileListHint,
  listPageInfo:async(_,path,start)=>{
   calls++;assert.equal(path,folder);assert.equal(start,offset);
   if(mode==='retired')ctx.connectionEpoch++;
   if(mode==='renamed')field.value='/sdcard/rfid';
   throw reason;
  }});
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 if(mode==='retired'||mode==='renamed')await ctx.loadFiles();
 else if(mode==='other'||mode==='busy'||mode==='room')await assert.rejects(ctx.loadFiles(),error=>error===reason);
 else{
  await assert.rejects(ctx.loadFiles(),error=>error.cause===reason&&error.deviceStatus===3);
  assert.match(target.textContent,/255 UTF-8 bytes/);
  assert.match(target.textContent,mode==='archive'?/Browse archive/:/Search library/);
  assert.equal(previous.disabled,!offset);assert.equal(next.disabled,true);assert.equal(next.onclick,null);
 }
 if(!['archive','library'].includes(mode)){
  assert.equal(target.textContent,'prior');assert.equal(typeof next.onclick,'function');
 }
 assert.equal(ctx.fileOffset,offset);assert.equal(calls,1);
});
for(const mode of ['record','raw','archivedRecord','archivedRaw','directory','outside','hidden','reserved','overlong','retired','queued','lost'])
test('Files launches the RFID inspector only for current library rows: '+mode,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},
  replaceChildren(...items){this.children=items;this.firstElementChild=items[0];},
  focus(options){this.focused=options.preventScroll;}});
 const directory=mode==='directory',folder=mode==='outside'?'/assets/rfid':mode==='hidden'?'/sdcard/rfid/.skip':
  mode==='reserved'?'/sdcard/rfid/ASSETS':mode.startsWith('archived')?'/sdcard/LfRFID/Box/Café/':'/sdcard/RfId/Box/Café/';
 const record=mode==='record'||mode==='archivedRecord';
 const name=record?'Letter.RfId':mode==='overlong'?'A'.repeat(60)+'.raw':'Bench.ask.RAW';
 const nodes=new Map([['#file-path',{value:folder}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 const opened=[];
 let queued,finish;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:16,filePages:[0],filePath:folder,
  $:id=>nodes.get(id),link:{connected:true},document:{createElement:element},rfidFileRequest,
  listPageInfo:async()=>({entries:[{name,size:20,directory}],hasMore:false}),
  runInteractive:work=>mode==='queued'?(queued=work):work(),showRfidNative:async(link,file)=>{
   assert.equal(link,ctx.link);opened.push([file.directory,file.name]);
   if(mode==='lost')await new Promise(resolve=>finish=resolve);
  }});
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();
 const actions=nodes.get('#file-results').children[0].children[0].children[0].children[2].children;
 const inspect=actions.find(button=>['RFID info','RAW statistics'].includes(button.textContent));
 if(['directory','outside','hidden','reserved','overlong'].includes(mode)){
  assert.equal(inspect,undefined);return;
 }
 const labels=actions.map(item=>item.textContent);
 assert.deepEqual(labels,record?['RFID info','Edit text','View text','Delete']:['RAW statistics','Delete']);
 if(mode==='retired')await ctx.loadFiles();
 const pending=inspect.onclick();
 if(mode==='queued'){nodes.get('#file-path').value='/sdcard';await queued();}
 if(mode==='lost'){ctx.connectionEpoch++;finish();}
 await pending;
 assert.deepEqual(opened,['retired','queued'].includes(mode)?[]:[[folder,name]]);
 assert.equal(!!inspect.focused,['record','raw','archivedRecord','archivedRaw'].includes(mode));
 assert.equal(ctx.fileOffset,16);assert.deepEqual(ctx.filePages,[0]);
 ctx.connectionEpoch++;await inspect.onclick();assert.ok(opened.length<=1);
});
for(const change of ['none','navigation','replacement','disconnect','reconnect','path','offset'])test('file list retires reply after '+change,async()=>{
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',{replaceChildren(){}}],['#file-next',{}],['#file-previous',{}]]);
 let resolve,created=0,requested;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',$:id=>nodes.get(id),link:{connected:true},
  listPage:(_,path,offset)=>{requested=[path,offset];return new Promise(done=>resolve=done);},
  document:{createElement:()=>{created++;return {append(){}};}}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 const pending=ctx.loadFiles();assert.deepEqual(requested,['/sdcard/a',0]);
 if(change==='navigation')ctx.page='home';
 if(change==='replacement')nodes.set('#file-results',{replaceChildren(){throw Error('stale update');}});
 if(change==='disconnect')ctx.link.connected=false;
 if(change==='reconnect')ctx.connectionEpoch++;
 if(change==='path')nodes.get('#file-path').value='/sdcard/b';
 if(change==='offset')ctx.fileOffset=16;
 resolve([]);await pending;
 assert.equal(created,change==='none'?2:0);
 if(change==='none')assert.equal(nodes.get('#file-results').textContent,'This folder is empty.');
});

for(const action of ['download','edit','preview','delete','folder','next'])test('file controls cannot act after reconnection: '+action,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 let commands=0,transfers=0,confirms=0;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',busy:false,
  $:id=>nodes.get(id),link:{connected:true,command(){commands++;throw Error('stale command');}},
  listPage:async()=>[{name:'test.txt',size:12,directory:action==='folder'}],
  document:{createElement:element},confirm(){confirms++;return true;},run:work=>work(),
  transfer(){transfers++;throw Error('stale transfer');}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();
 const row=nodes.get('#file-results').children[0].children[0].children[0];
 const button=action==='next'?nodes.get('#file-next'):action==='edit'?row.children[2].children[0]:action==='delete'?row.children[2].children.at(-1):action==='preview'?row.children[2].children.at(-2):row.children[0].children[0];
 ctx.connectionEpoch++;
 await button.onclick();
 assert.equal(commands,0);assert.equal(transfers,0);assert.equal(confirms,0);
 assert.equal(ctx.fileOffset,0);assert.equal(ctx.filePath,'/sdcard/a');
});

for(const action of ['download','edit','delete'])for(const retire of ['none','reconnect','navigation'])for(const failure of [false,true])test(`file action completion: ${action}, ${retire}, failure=${failure}`,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;},click(){}});
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 let accept,reject,pending,lists=0;const events=[];
 const wait=()=>new Promise((yes,no)=>{accept=yes;reject=no;});
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',busy:false,
  $:id=>nodes.get(id),link:{connected:true,command:wait},encode:value=>value,
  listPage:async()=>{lists++;return [{name:'test.txt',size:12,directory:false}];},
  document:{createElement:element},confirmAction:async()=>true,run:work=>{pending=work();pending.catch(()=>{});return pending;},
  transfer:wait,record:value=>events.push(value),notify:value=>events.push(value),showEditor:()=>events.push('editor'),
  URL:{createObjectURL:()=>{events.push('download');return 'blob:test';},revokeObjectURL(){}},setTimeout(){},TextDecoder,Uint8Array});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const row=nodes.get('#file-results').children[0].children[0].children[0];
 const button=action==='download'?row.children[0].children[0]:action==='edit'?row.children[2].children[0]:row.children[2].children.at(-1);
 button.onclick();
 await new Promise(resolve=>setImmediate(resolve));
 if(retire==='reconnect')ctx.connectionEpoch++;
 if(retire==='navigation')ctx.page='home';
 if(failure)reject(Error('Late failure'));else accept(new Blob(['text']));
 if(failure&&retire==='none')await assert.rejects(pending,/Late failure/);else await pending;
 if(retire!=='none'||failure){assert.deepEqual(events,[]);assert.equal(lists,1);}
 else {assert.ok(events.length);assert.equal(lists,action==='delete'?2:1);}
});

test('old transfer cleanup leaves replacement cancel control unchanged',async()=>{
 const old={hidden:true},replacement={hidden:false},nodes=new Map([['#transfer-cancel',old],['#file-transfer',{}]]);let finish;
 const ctx=vm.createContext({$:id=>nodes.get(id),cancelTransfer:true});
 vm.runInContext(source.slice(source.indexOf('async function transfer(work){'),source.indexOf('async function loadFiles(){')),ctx);
 const pending=ctx.transfer(()=>new Promise(resolve=>finish=resolve));assert.equal(old.hidden,false);
 nodes.set('#transfer-cancel',replacement);finish();await pending;assert.equal(replacement.hidden,false);
});

for(const bom of [false,true])test(`file editor preserves UTF-8 text including BOM=${bom}`,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 const text=(bom?'\ufeff':'')+'print("ação")\n',bytes=new TextEncoder().encode(text);let opened;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',busy:false,
  $:id=>nodes.get(id),link:{connected:true},listPage:async()=>[{name:'test.lua',size:bytes.length,directory:false}],
  document:{createElement:element},run:work=>work(),transfer:async()=>new Blob([bytes]),TextDecoder,Uint8Array,
  showEditor:(path,value)=>{opened={path,value};}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const row=nodes.get('#file-results').children[0].children[0].children[0];await row.children[2].children[0].onclick();
 assert.equal(opened.path,'/sdcard/a/test.lua');assert.equal(opened.value,text);
 assert.deepEqual(new TextEncoder().encode(opened.value),bytes);
});

test('large files offer bounded text preview without an editor',async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);let selected;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',busy:false,
  $:id=>nodes.get(id),link:{connected:true},listPage:async()=>[{name:'large.log',size:1000000,directory:false}],
  document:{createElement:element},run:work=>work(),previewTextFile:async(_,file)=>{selected=file;}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const actions=nodes.get('#file-results').children[0].children[0].children[0].children[2].children;
 assert.deepEqual(actions.map(button=>button.textContent),['View text','Delete']);await actions[0].onclick();
 assert.equal(selected.path,'/sdcard/a/large.log');assert.equal(selected.size,1000000);
});

test('flash asset listing has no edit or delete and disables storage mutations',async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/assets/config'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}],['#file-upload',{}],['#file-mkdir',{}],['#file-access',{}]]);
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/assets/config',busy:false,
  $:id=>nodes.get(id),link:{connected:true},listPage:async()=>[{name:'test.conf',size:12,directory:false}],document:{createElement:element}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const actions=nodes.get('#file-results').children[0].children[0].children[0].children[2].children;
 assert.deepEqual(actions.map(button=>button.textContent),['View text']);
 assert.equal(nodes.get('#file-upload').disabled,true);assert.equal(nodes.get('#file-mkdir').disabled,true);
 assert.match(nodes.get('#file-access').textContent,/read-only/);
 nodes.get('#file-path').value='/sdcard';await ctx.loadFiles();
 assert.equal(nodes.get('#file-upload').disabled,false);assert.equal(nodes.get('#file-mkdir').disabled,false);
});

for(const root of ['/sdcard','/assets'])for(const format of ['mp3','WAV','mp4','M4V','mov'])test(`Files hands ${root} ${format} to the existing media workflow`,async()=>{
 const element=()=>({children:[],dataset:{},append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:root+'/music'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}],['#player-file',element()]]),events=[];
 const name='track.'+format,audio=/mp3|wav/i.test(format);
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:root+'/music',busy:false,
  $:id=>nodes.get(id),link:{connected:true},listPage:async()=>[{name,size:1000000,directory:false}],document:{createElement:element},
  run:work=>work(),leavePage:async()=>events.push('leave'),render:()=>events.push('render'),readPlayerStatus:async()=>events.push('status'),
  showVideoInfo:async(_,file)=>events.push(file.path)});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const actions=nodes.get('#file-results').children[0].children[0].children[0].children[2].children;
 if(root==='/assets')assert.ok(!actions.some(button=>['Delete','Edit text'].includes(button.textContent)));
 await actions.find(button=>button.textContent===(audio?'Open in Player':'Video details')).onclick();
 assert.equal(ctx.page,audio?'player':'folder');
 if(audio){assert.deepEqual(events,['leave','render','status']);assert.equal(nodes.get('#player-file').dataset.path,root+'/music/'+name);}
 else assert.deepEqual(events,[root+'/music/'+name]);
});
for(const retire of ['none','reconnect','navigation'])test(`audio file handoff drains cleanup before navigation: ${retire}`,async()=>{
 const element=()=>({children:[],dataset:{},append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/assets/music'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}],['#player-file',element()]]);
 let finish,renders=0;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/assets/music',busy:false,
  $:id=>nodes.get(id),link:{connected:true},listPage:async()=>[{name:'track.wav',size:1000000,directory:false}],document:{createElement:element},
  run:work=>work(),leavePage:()=>new Promise(resolve=>finish=resolve),render:()=>{renders++;},readPlayerStatus:async()=>{}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const actions=nodes.get('#file-results').children[0].children[0].children[0].children[2].children;
 const pending=actions.find(button=>button.textContent==='Open in Player').onclick();assert.equal(renders,0);
 if(retire==='reconnect')ctx.connectionEpoch++;if(retire==='navigation')ctx.page='home';
 finish();await pending;assert.equal(renders,retire==='none'?1:0);
 if(retire==='none')assert.equal(nodes.get('#player-file').dataset.path,'/assets/music/track.wav');
});

for(const retire of [false,true])test(`image row opens bounded preview only in its session, retired=${retire}`,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/assets/img'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);let selected;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/assets/img',busy:false,
  $:id=>nodes.get(id),link:{connected:true},listPage:async()=>[{name:'picture.PNG',size:100000,directory:false}],document:{createElement:element},
  run:work=>work(),showImagePreview:async(_,file)=>{selected=file;}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const actions=nodes.get('#file-results').children[0].children[0].children[0].children[2].children;
 if(retire)ctx.connectionEpoch++;
 await actions.find(button=>button.textContent==='View image').onclick();
 if(retire)assert.equal(selected,undefined);else {assert.equal(selected.path,'/assets/img/picture.PNG');assert.equal(selected.size,100000);}
});


for(const empty of [false,true])test('file listing preserves selected grid mode, empty='+empty,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard'}],['#file-results',element()],['#file-grid',{checked:true}],['#file-next',{}],['#file-previous',{}]]);
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard',busy:false,$:id=>nodes.get(id),link:{connected:true},
  listPage:async()=>empty?[]:[{name:'folder',size:0,directory:true}],document:{createElement:element}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();assert.match(nodes.get('#file-results').className,/(^| )file-grid$/);
 if(empty)assert.equal(nodes.get('#file-results').textContent,'This folder is empty.');
 else assert.equal(nodes.get('#file-results').children[0].children[0].children.length,1);
});

for(const retire of ['none','navigation','reconnect','disconnect'])test('delete decision is scoped to its original file view: '+retire,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 let decide,writes=0;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',busy:false,
  $:id=>nodes.get(id),link:{connected:true,command:async()=>{writes++;}},encode:value=>value,
  listPage:async()=>[{name:'scratch.txt',size:12,directory:false}],document:{createElement:element},
  confirmAction:()=>new Promise(resolve=>decide=resolve),run:work=>work(),record(){},notify(){}});
 ctx.listPageInfo=async(...args)=>({entries:await ctx.listPage(...args),hasMore:false});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const row=nodes.get('#file-results').children[0].children[0].children[0];
 const pending=row.children[2].children.at(-1).onclick();
 assert.equal(writes,0);
 if(retire==='navigation')ctx.page='home';
 if(retire==='reconnect')ctx.connectionEpoch++;
 if(retire==='disconnect')ctx.link.connected=false;
 decide(true);await pending;
 assert.equal(writes,retire==='none'?1:0);
});

for(const hasMore of [false,true])test('Files Next follows acknowledged page state: '+hasMore,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 let loads=0;
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard',busy:false,
  $:id=>nodes.get(id),link:{connected:true},document:{createElement:element},run:work=>{loads++;return work();},
  listPageInfo:async()=>({entries:[{name:'folder',size:0,directory:true}],hasMore})});
 ctx.runInteractive=work=>ctx.busy?undefined:ctx.run(work);
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();assert.equal(nodes.get('#file-next').disabled,!hasMore);
 nodes.get('#file-next').onclick();assert.equal(loads,hasMore?1:0);assert.equal(ctx.fileOffset,hasMore?1:0);
});

for(const name of ['capture.pcap','capture.PCAPNG','firmware.bin','radio.hb','._capture.pcap','notes.txt','signal.sub','remote.ir','card.nfc','app.lua','app.js','settings.conf'])test('file action selection: '+name,async()=>{
 const element=()=>({children:[],append(...items){this.children.push(...items);},replaceChildren(...items){this.children=items;}});
 const nodes=new Map([['#file-path',{value:'/sdcard/a'}],['#file-results',element()],['#file-next',{}],['#file-previous',{}]]);
 const ctx=vm.createContext({page:'folder',connectionEpoch:1,fileOffset:0,filePages:[],filePath:'/sdcard/a',
  $:id=>nodes.get(id),link:{connected:true},listPageInfo:async()=>({entries:[{name,size:100,directory:false}],hasMore:false}),
  document:{createElement:element}});
 vm.runInContext(source.slice(source.indexOf('async function loadFiles(){'),source.indexOf('function showEditor(')),ctx);
 await ctx.loadFiles();const row=nodes.get('#file-results').children[0].children[0].children[0];
 const binary=['capture.pcap','capture.PCAPNG','firmware.bin','radio.hb','._capture.pcap'].includes(name);
 assert.deepEqual(row.children[2].children.map(button=>button.textContent),binary?['Delete']:['Edit text','View text','Delete']);
 assert.equal(row.children[0].children[0].textContent,name);
 assert.equal(typeof row.children[0].children[0].onclick,'function');
});
