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
import {createInteractiveAction} from '../src/interactive_action.mjs';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
function fixture(){
 const events=[];
 const context=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),busy:false,connectionEpoch:1,notify:(...args)=>events.push(['toast',...args]),record:value=>events.push(['activity',value])});
 vm.runInContext(source.slice(source.indexOf('async function run(work, success) {'),source.indexOf('function panel(')),context);
 return {context,events};
}
for(const outcome of ['success','failure'])for(const retired of [false,true])test(`action ${outcome} feedback ${retired?'retired':'current'}`,async()=>{
 const {context,events}=fixture();let resolve,reject;
 const pending=context.run(()=>new Promise((yes,no)=>{resolve=yes;reject=no;}),'Saved');
 assert.equal(context.busy,true);
 if(retired)context.connectionEpoch++;
 if(outcome==='success')resolve();else reject(Error('Write failed'));
 await pending;assert.equal(context.busy,false);
 if(retired)assert.deepEqual(events,[]);
 else if(outcome==='success')assert.deepEqual(events,[['activity','Saved'],['toast','Saved']]);
 else assert.deepEqual(events,[['toast','Write failed',true],['activity','Write failed']]);
});
test('retired action drains before a new command can enter the shared gate',async()=>{
 const {context,events}=fixture();let resolve,ran=0;
 const pending=context.run(()=>new Promise(done=>resolve=done),'Old result');context.connectionEpoch++;
 await context.run(()=>ran++,'New result');assert.equal(ran,0);assert.equal(context.busy,true);
 resolve();await pending;assert.deepEqual(events,[]);
 await context.run(()=>ran++,'New result');assert.equal(ran,1);assert.equal(context.busy,false);
 assert.deepEqual(events,[['activity','New result'],['toast','New result']]);
});
test('synchronous failure releases gate and remains visible in its session',async()=>{
 const {context,events}=fixture();await context.run(()=>{throw Error('Invalid input');});
 assert.equal(context.busy,false);assert.deepEqual(events,[['toast','Invalid input',true],['activity','Invalid input']]);
});

test('interactive action explains a busy gate without queueing device commands',async()=>{
 const {context,events}=fixture();let resolve,ran=0;
 const pending=context.run(()=>new Promise(done=>resolve=done));
 await context.runInteractive(()=>ran++);
 assert.equal(ran,0);assert.equal(context.busy,true);
 assert.deepEqual(events,[['toast','Highboy is finishing another request. Please try again in a moment.']]);
 resolve();await pending;
 assert.equal(ran,0);
 await context.runInteractive(()=>ran++,'Opened');
 assert.equal(ran,1);assert.equal(context.busy,false);
});
test('background contention remains silent while interactive failures use normal feedback',async()=>{
 const {context,events}=fixture();context.busy=true;
 await context.run(()=>{throw Error('must not run');});
 assert.deepEqual(events,[]);
 context.busy=false;
 await context.runInteractive(()=>{throw Error('Archive unavailable');});
 assert.equal(context.busy,false);
 assert.deepEqual(events,[['toast','Archive unavailable',true],['activity','Archive unavailable']]);
});

for(const id of ['web-account','usb-route','charge-enable','charge-pause','storage-test',
 'storage-info','speaker-test','audio-spectrum','mic-recorder','motion-open',
 'power-registers','power-supply','i2c-scan','storage-format','storage-remount',
 'storage-eject','flash-info','identity-open','p4-restart','deep-sleep','power-off',
 'c5-status','clock-open','wallpaper-open','theme-browse','theme-apply']){
 test(`settings ${id} explains contention without starting a second operation`,async()=>{
  const {context,events}=fixture(),nodes=new Map();
  context.$=selector=>{if(!nodes.has(selector))nodes.set(selector,{append(){},value:''});return nodes.get(selector);};
  context.panel=()=>'';context.builtinThemes=[];context.ledColorNames=[];
  context.link={connected:false};
  const code=source.slice(source.indexOf('function renderSettings(){'),source.indexOf('async function readBattery(){'));
  vm.runInContext(code,context);context.renderSettings();context.link.connected=true;
  let release,opened=0;context.showRecorder=async()=>{opened++;};
  const pending=context.run(()=>new Promise(resolve=>release=resolve));
  await nodes.get('#'+id).onclick();
  assert.equal(context.busy,true);assert.equal(opened,0);
  assert.deepEqual(events,[['toast','Highboy is finishing another request. Please try again in a moment.']]);
  release();await pending;
  if(id==='mic-recorder'){await nodes.get('#'+id).onclick();assert.equal(opened,1);assert.equal(context.busy,false);}
 });
}

for(const id of ['player-previous','player-next','player-library','player-volume',
 'video-browse','player-browse','player-refresh','player-play','player-pause','player-seek']){
 test(`Player ${id} reports contention without deferring playback or opening a dialog`,async()=>{
  const {context,events}=fixture(),nodes=new Map();
  context.$=selector=>{if(!nodes.has(selector))nodes.set(selector,{dataset:{},value:'0'});return nodes.get(selector);};
  context.panel=()=>'';context.playerSequence={cancel(){}};context.link={connected:false};
  context.readPlayerStatus=async()=>{throw Error('unexpected background request');};
  vm.runInContext(source.slice(source.indexOf('function renderPlayer(){'),source.indexOf('async function readPlayerStatus')),context);
  context.renderPlayer();context.link.connected=true;
  let release,opened=0;context.pickMusicLibrary=async()=>{opened++;return null;};
  const pending=context.run(()=>new Promise(resolve=>release=resolve));
  const control=nodes.get('#'+id);
  await (id==='player-seek'?control.onchange():control.onclick());
  assert.equal(context.busy,true);assert.equal(opened,0);
  assert.deepEqual(events,[['toast','Highboy is finishing another request. Please try again in a moment.']]);
  release();await pending;assert.equal(opened,0);
  if(id==='player-library'){await control.onclick();assert.equal(opened,1);assert.equal(context.busy,false);}
 });
}

for(const id of ['file-sd','file-assets','file-refresh','file-up','file-previous','file-upload','file-mkdir','upload-input']){
 test(`Files ${id} reports contention without changing folder, page or deferred writes`,async()=>{
  const {context,events}=fixture(),nodes=new Map();let requests=0,pickers=0;
  context.$=selector=>{if(!nodes.has(selector))nodes.set(selector,{click(){pickers++;}});return nodes.get(selector);};
  Object.assign(context,{page:'folder',filePath:'/sdcard/a',filePages:[0],fileOffset:16,panel:()=>'',link:{connected:false},
   cancelTransfer:false,loadFiles:async()=>{requests++;},requestText:async()=>{requests++;return null;}});
  vm.runInContext(source.slice(source.indexOf('function renderFiles(){'),source.indexOf('function transferProgress(')),context);
  context.renderFiles();context.link.connected=true;
  let release;const pending=context.run(()=>new Promise(resolve=>release=resolve));
  if(id==='upload-input'){const target={files:[{name:'scratch.txt'}],value:'scratch.txt'};nodes.get('#'+id).onchange({target});assert.equal(target.value,'');}
  else await nodes.get('#'+id).onclick();
  assert.deepEqual(events,[['toast','Highboy is finishing another request. Please try again in a moment.']]);
  assert.equal(context.fileOffset,16);assert.equal(context.filePages.length,1);
  assert.equal(nodes.get('#file-path').value,'/sdcard/a');assert.equal(requests,0);assert.equal(pickers,0);
  nodes.get('#transfer-cancel').onclick();assert.equal(context.cancelTransfer,true);
  release();await pending;assert.equal(requests,0);assert.equal(pickers,0);
  if(id==='file-refresh'){await nodes.get('#'+id).onclick();assert.equal(requests,1);assert.equal(context.fileOffset,0);}
 });
}

test('rendered Player library waits for telemetry and consumes only one click',async()=>{
 const {context,events}=fixture(),nodes=new Map();
 context.$=selector=>{if(!nodes.has(selector))nodes.set(selector,{dataset:{},value:'0'});return nodes.get(selector);};
 context.panel=()=>'';context.playerSequence={cancel(){}};context.link={connected:false};
 vm.runInContext(source.slice(source.indexOf('function renderPlayer(){'),source.indexOf('async function readPlayerStatus')),context);
 context.renderPlayer();context.link.connected=true;
 let release,opened=0;context.pickMusicLibrary=async()=>{opened++;return null;};
 context.refreshTask=context.run(()=>new Promise(resolve=>release=resolve));
 const button=nodes.get('#player-library');const action=button.onclick();await button.onclick();
 assert.equal(opened,0);release();await action;assert.equal(opened,1);assert.deepEqual(events,[]);
});
for(const retired of ['navigation','disconnect'])test('pending rendered action is discarded on '+retired,async()=>{
 const {context,events}=fixture();let release,opened=0;
 context.refreshTask=context.run(()=>new Promise(resolve=>release=resolve));
 const action=context.runInteractive(()=>opened++);
 if(retired==='navigation')context.navigationSequence++;else context.connectionEpoch++;
 release();await action;assert.equal(opened,0);assert.deepEqual(events,[]);
});
