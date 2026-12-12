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
import {PlayerSequence} from '../src/player_sequence.mjs';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
test('Player seek sends an absolute little-endian target and does not retry a rejection',async()=>{
 const node={value:'123456'},calls=[];let fail=false,reads=0;
 const context=vm.createContext({connectionEpoch:1,playerSequence:new PlayerSequence(),$:()=>node,runInteractive:work=>work(),run:work=>work(),Uint8Array,DataView,Number,readPlayerStatus:async()=>{reads++;},page:'player',link:{connected:true,command:async(...args)=>{calls.push(args);if(fail)throw new Error('busy');}}});
 const start=source.indexOf(" $('#player-seek').onchange=");
 vm.runInContext(source.slice(start,source.indexOf('\n',start)),context);
 await node.onchange();assert.equal(calls.length,1);assert.equal(calls[0][0],10);assert.equal(calls[0][1],0x14);assert.equal(new DataView(calls[0][2].buffer).getUint32(0,true),123456);assert.equal(reads,1);
 fail=true;await assert.rejects(node.onchange(),/busy/);assert.equal(calls.length,2);assert.equal(reads,1);
});
test('Player status enables seek only for active known-duration playback and preserves a dragged target',async()=>{
 const nodes=new Map();const $=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{path:'/sdcard/test.wav'},value:0});return nodes.get(id);};
 const data=new Uint8Array(18),view=new DataView(data.buffer);data[0]=1;view.setUint32(2,5000,true);view.setUint32(6,60000,true);view.setUint32(10,44100,true);
 const document={activeElement:null};const context=vm.createContext({connectionEpoch:1,playerSequence:new PlayerSequence(),$,document,playerPaused:false,page:'player',DataView,Math,String,link:{connected:true,command:async()=>data}});
 vm.runInContext(source.slice(source.indexOf('async function readPlayerStatus(allowAdvance=true){'),source.indexOf('let diagnosticHistory=')),context);
 await context.readPlayerStatus();assert.equal($('#player-seek').disabled,false);assert.equal($('#player-seek').value,5000);assert.equal($('#player-seek').max,60000);
 document.activeElement=$('#player-seek');$('#player-seek').value=30000;await context.readPlayerStatus();assert.equal($('#player-seek').value,30000);
 view.setUint32(6,0,true);await context.readPlayerStatus();assert.equal($('#player-seek').disabled,true);
 data[0]=0;view.setUint32(6,60000,true);await context.readPlayerStatus();assert.equal($('#player-seek').disabled,true);
});

function statusFixture(){
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{path:'/sdcard/a.wav'},disabled:false});return nodes.get(id);};
 let resolve,reject;
 const context=vm.createContext({connectionEpoch:1,playerSequence:new PlayerSequence(),$,document:{activeElement:null},playerPaused:false,page:'player',
  link:{connected:true,command:()=>new Promise((yes,no)=>{resolve=yes;reject=no;})}});
 vm.runInContext(source.slice(source.indexOf('async function readPlayerStatus(allowAdvance=true){'),source.indexOf('let diagnosticHistory=')),context);
 return {context,$,nodes,resolve:data=>resolve(data),reject:error=>reject(error)};
}
for(const change of ['page','replacement','disconnect','reconnect'])test('Player ignores a late status after '+change,async()=>{
 const f=statusFixture(),status=f.$('#player-status'),pending=f.context.readPlayerStatus();
 if(change==='reconnect')f.context.connectionEpoch++;
 else if(change==='page')f.context.page='wifi';
 else if(change==='disconnect')f.context.link.connected=false;
 else f.nodes.set('#player-status',{});
 f.resolve(new Uint8Array(18));await pending;assert.equal(status.textContent,undefined);
});
for(const failure of ['timeout','malformed'])test('Player disables stale controls after '+failure+' and supports refresh',async()=>{
 const f=statusFixture(),pending=f.context.readPlayerStatus();
 if(failure==='timeout')f.reject(Error('timeout'));else{const data=new Uint8Array(18);data[0]=2;f.resolve(data);}
 await assert.rejects(pending);assert.match(f.$('#player-status').textContent,/unavailable/);
 for(const id of ['player-play','player-pause','player-seek'])assert.equal(f.$('#'+id).disabled,true);
 assert.equal(f.$('#player-stop').disabled,false);
 const retry=f.context.readPlayerStatus();f.resolve(new Uint8Array(18));await retry;
 assert.equal(f.$('#player-status').textContent,'Stopped');assert.equal(f.$('#player-play').disabled,false);
});
test('Player track selection refreshes state without enabling a second playback',async()=>{
 const nodes=new Map([['#player-browse',{}],['#player-refresh',{}],['#player-file',{dataset:{}}],['#player-play',{disabled:true}]]);
 let reads=0;
 const context=vm.createContext({connectionEpoch:1,playerSequence:new PlayerSequence(),$:id=>nodes.get(id),page:'player',link:{connected:true},runInteractive:fn=>fn(),run:fn=>fn(),
  pickFile:async()=>({name:'a.wav',path:'/sdcard/a.wav'}),readPlayerStatus:async()=>{reads++;}});
 const start=source.indexOf(" $('#player-browse').onclick="),end=source.indexOf(" $('#player-play').onclick=",start);
 vm.runInContext(source.slice(start,end),context);await nodes.get('#player-browse').onclick();
 assert.equal(reads,1);assert.equal(nodes.get('#player-play').disabled,true);
 assert.equal(nodes.get('#player-file').dataset.path,'/sdcard/a.wav');
});

test('natural end advances once using the playing catalog, not a later selection',async()=>{
 const sequence=new PlayerSequence(),tracks=[{name:'a.wav',path:'/sdcard/a.wav'},{name:'b.wav',path:'/sdcard/b.wav'}];sequence.arm(tracks[0],tracks);
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{path:'/sdcard/other.wav'}});return nodes.get(id);};
 let starts=0;
 const context=vm.createContext({connectionEpoch:1,$,document:{activeElement:null},page:'player',playerPaused:false,playerSequence:sequence,playerLibrary:[],
  link:{connected:true,command:async()=>new Uint8Array(18)},
  switchTrack:async(_,file)=>{starts++;assert.equal(file.path,'/sdcard/b.wav');return true;},adjacentTrack:()=>{throw Error('must use selected library');}});
 vm.runInContext(source.slice(source.indexOf('async function readPlayerStatus(allowAdvance=true){'),source.indexOf('let diagnosticHistory=')),context);
 await context.readPlayerStatus();assert.equal(starts,1);assert.equal($('#player-file').dataset.path,'/sdcard/b.wav');assert.equal(sequence.file.path,'/sdcard/b.wav');
 sequence.cancel();await context.readPlayerStatus();assert.equal(starts,1);
});
test('navigation while resolving next track prevents automatic start',async()=>{
 const sequence=new PlayerSequence();sequence.arm({name:'a.wav',path:'/sdcard/a.wav'});
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{path:'/sdcard/a.wav'}});return nodes.get(id);};let starts=0,context;
 context=vm.createContext({connectionEpoch:1,$,document:{activeElement:null},page:'player',playerPaused:false,playerSequence:sequence,
  link:{connected:true,command:async()=>new Uint8Array(18)},switchTrack:async()=>{starts++;},
  adjacentTrack:async()=>{context.page='home';return {name:'b.wav',path:'/sdcard/b.wav'};}});
 vm.runInContext(source.slice(source.indexOf('async function readPlayerStatus(allowAdvance=true){'),source.indexOf('let diagnosticHistory=')),context);
 await context.readPlayerStatus();assert.equal(starts,0);
});
test('manual Stop during busy refresh cancels sequence immediately and waits to send',async()=>{
 const sequence=new PlayerSequence();sequence.arm({path:'/sdcard/a.wav'});
 const control={},nodes=new Map([['#player-stop',control]]),calls=[];let reads=0,context;
 context=vm.createContext({connectionEpoch:1,$:id=>nodes.get(id),page:'player',busy:true,playerSequence:sequence,
  link:{connected:true,command:async(_,op)=>calls.push(op)},
  setTimeout:fn=>{context.busy=false;fn();},
  run:async work=>work(),readPlayerStatus:async()=>reads++});
 const start=source.indexOf(" $('#player-stop').onclick="),end=source.indexOf(" $('#player-pause').onclick=",start);
 vm.runInContext(source.slice(start,end),context);
 const pending=control.onclick();assert.equal(sequence.file,null);await pending;
 assert.deepEqual(calls,[0x11]);assert.equal(reads,1);
});

for(const failure of ['command','status'])test('manual Stop remains retryable after '+failure+' failure',async()=>{
 const sequence=new PlayerSequence();sequence.arm({path:'/sdcard/a.wav'});
 const control={},status={},nodes=new Map([['#player-stop',control],['#player-status',status]]);let fail=true,sends=0,reads=0;
 const ctx=vm.createContext({connectionEpoch:1,$:id=>nodes.get(id),page:'player',busy:false,playerSequence:sequence,
  link:{connected:true,command:async()=>{sends++;if(fail&&failure==='command')throw Error('busy');}},
  runInteractive:work=>work(),run:work=>work(),readPlayerStatus:async()=>{reads++;if(fail)throw Error('timeout');control.disabled=true;}});
 const start=source.indexOf(" $('#player-stop').onclick="),end=source.indexOf(" $('#player-pause').onclick=",start);
 vm.runInContext(source.slice(start,end),ctx);
 await assert.rejects(control.onclick());assert.equal(control.disabled,false);assert.match(status.textContent,/Stop not confirmed/);assert.equal(sequence.file,null);
 fail=false;await control.onclick();assert.equal(sends,2);assert.equal(reads,failure==='command'?1:2);assert.equal(control.disabled,true);
});


for(const change of ['page','replacement','disconnect','reconnect'])test('late Player error does not cancel a newer playback sequence after '+change,async()=>{
 const f=statusFixture(),old=f.$('#player-status'),pending=f.context.readPlayerStatus();
 if(change==='reconnect')f.context.connectionEpoch++;else if(change==='page')f.context.page='home';else if(change==='disconnect')f.context.link.connected=false;else f.nodes.set('#player-status',{});
 f.context.playerSequence.arm({path:'/sdcard/new.wav'});
 f.reject(Error('old request timed out'));await pending;
 assert.equal(f.context.playerSequence.file.path,'/sdcard/new.wav');assert.equal(old.textContent,undefined);
});
for(const change of ['page','replacement','disconnect','reconnect','none'])test('video picker opens metadata only in its original live Player view: '+change,async()=>{
 const button={},nodes=new Map([['#video-browse',button]]);let resolve,opened=0;
 const ctx=vm.createContext({connectionEpoch:1,$:id=>nodes.get(id),page:'player',link:{connected:true},runInteractive:work=>work(),run:work=>work(),pickFile:()=>new Promise(done=>resolve=done),showVideoInfo:async()=>opened++});
 const start=source.indexOf(" $('#video-browse').onclick="),end=source.indexOf('\n',start);vm.runInContext(source.slice(start,end),ctx);
 const pending=button.onclick();if(change==='reconnect')ctx.connectionEpoch++;else if(change==='page')ctx.page='home';else if(change==='replacement')nodes.set('#video-browse',{});else if(change==='disconnect')ctx.link.connected=false;
 resolve({name:'movie.mp4',path:'/sdcard/movie.mp4'});await pending;assert.equal(opened,change==='none'?1:0);
});

test('reconnect during automatic track switch cannot arm the new session',async()=>{
 const f=statusFixture(),sequence=f.context.playerSequence;
 const tracks=[{name:'a.wav',path:'/sdcard/a.wav'},{name:'b.wav',path:'/sdcard/b.wav'}];
 sequence.arm(tracks[0],tracks);
 f.context.switchTrack=async()=>{f.context.connectionEpoch++;sequence.cancel();return true;};
 const pending=f.context.readPlayerStatus();f.resolve(new Uint8Array(18));await pending;
 assert.equal(sequence.file,null);assert.equal(f.$('#player-file').dataset.path,'/sdcard/a.wav');
});

for(const action of ['play','pause','seek','stop'])test('Player '+action+' acknowledgement cannot refresh or arm a reconnected session',async()=>{
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{path:'/sdcard/a.wav'},value:'1000',textContent:'a.wav'});return nodes.get(id);};
 let resolve,reads=0;
 const sequence=new PlayerSequence();
 const ctx=vm.createContext({connectionEpoch:1,page:'player',busy:false,$,playerSequence:sequence,playerLibrary:[],playerPaused:false,
  encode:value=>new TextEncoder().encode(value),runInteractive:work=>work(),run:work=>work(),readPlayerStatus:async()=>reads++,
  link:{connected:true,command:()=>new Promise(done=>resolve=done)}});
 const selector=" $('#player-"+action+"').";
 const start=source.indexOf(selector),end=action==='stop'?source.indexOf(" $('#player-pause').onclick=",start):source.indexOf('\n',start);
 vm.runInContext(source.slice(start,end),ctx);
 const control=$('#player-'+action),pending=action==='seek'?control.onchange():control.onclick();
 ctx.connectionEpoch++;sequence.arm({path:'/sdcard/new.wav'});
 resolve(new Uint8Array());await pending;
 assert.equal(reads,0);assert.equal(sequence.file.path,'/sdcard/new.wav');
});
for(const action of ['browse','library'])test('Player '+action+' selection cannot replace a reconnected selection',async()=>{
 const nodes=new Map(),$=id=>{if(!nodes.has(id))nodes.set(id,{dataset:{path:'/sdcard/original.wav'}});return nodes.get(id);};let resolve,reads=0;
 const picker=()=>new Promise(done=>resolve=done);
 const ctx=vm.createContext({connectionEpoch:1,page:'player',$,playerLibrary:[],link:{connected:true},runInteractive:work=>work(),run:work=>work(),pickFile:picker,pickMusicLibrary:picker,readPlayerStatus:async()=>reads++});
 const start=source.indexOf(" $('#player-"+action+"').onclick="),end=source.indexOf(action==='browse'?" $('#player-refresh').onclick=":" $('#player-volume').onclick=",start);
 vm.runInContext(source.slice(start,end),ctx);
 const pending=$('#player-'+action).onclick();ctx.connectionEpoch++;
 const file={name:'late.wav',path:'/sdcard/late.wav'};resolve(action==='browse'?file:{file,tracks:[file]});await pending;
 assert.equal(reads,0);assert.equal($('#player-file').dataset.path,'/sdcard/original.wav');
});

for(const error of [0,257])test('inactive playback does not attribute old telemetry to a newly selected file, error '+error,async()=>{
 const f=statusFixture(),data=new Uint8Array(18),view=new DataView(data.buffer);
 view.setUint32(2,10000,true);view.setUint32(6,20000,true);view.setUint32(10,16000,true);view.setUint32(14,error,true);
 const pending=f.context.readPlayerStatus();f.resolve(data);await pending;
 assert.equal(f.$('#player-time').textContent,'0:00');assert.equal(f.$('#player-duration').textContent,'—');assert.equal(f.$('#player-rate').textContent,'—');
 assert.equal(f.$('#player-progress').value,0);assert.equal(f.$('#player-seek').disabled,true);assert.equal(f.$('#player-seek').value,0);
 assert.equal(f.$('#player-status').textContent,error?'Playback error 0x101':'Stopped');assert.equal(f.$('#player-play').disabled,false);
});
