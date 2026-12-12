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
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
import {HoldTransmission} from '../src/hold_transmission.mjs';
const deferred=()=>{let resolve;const promise=new Promise(done=>resolve=done);return {promise,resolve};};

test('release during pending start stops immediately after acknowledgement',async()=>{
 const starting=deferred(),events=[];
 const tx=new HoldTransmission(async()=>{events.push('start');await starting.promise;},async()=>events.push('stop'));
 const work=tx.press();tx.release();assert.deepEqual(events,['start']);
 starting.resolve();await work;assert.deepEqual(events,['start','stop']);assert.equal(tx.pending,false);
});
test('a held press is one native start; repeated input cannot enqueue more transmissions',async()=>{
 let starts=0,stops=0;
 const tx=new HoldTransmission(async()=>starts++,async()=>stops++);
 const work=tx.press();await tx.press();await Promise.resolve();
 assert.equal(starts,1);assert.equal(stops,0);tx.release();await work;assert.equal(stops,1);
 const again=tx.press();tx.release();await again;assert.equal(starts,2);assert.equal(stops,2);
});
test('preflight can notice release and avoid starting a cancelled press',async()=>{
 const preflight=deferred();let sends=0;
 const tx=new HoldTransmission(async isHeld=>{await preflight.promise;if(isHeld())sends++;},async()=>{});
 const work=tx.press();tx.release();preflight.resolve();await work;assert.equal(sends,0);
});
test('failed start still requests cleanup and failed cleanup releases browser lock',async()=>{
 let stops=0;
 const tx=new HoldTransmission(async()=>{throw new Error('start failed');},async()=>stops++);
 await assert.rejects(tx.press(),/start failed/);assert.equal(stops,1);assert.equal(tx.pending,false);
 const failed=new HoldTransmission(async()=>{},async()=>{throw new Error('cleanup failed');});
 const work=failed.press();failed.release();await assert.rejects(work,/cleanup failed/);assert.equal(failed.pending,false);
});

test('actual hold button serializes release behind start and checks device completion',async()=>{
 const {encodeSavedSignal}=await import('../src/subghz_config.mjs');
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const implementation=source.slice(source.indexOf('function bindSubGHzHold(){'),source.indexOf('function bindInfrared(){'));
 const listeners={},button={disabled:false,classList:{add(){},remove(){}},setAttribute(){},style:{}},commands=[];
 const started=deferred(),sent=deferred();let pending;
 const context=vm.createContext({HoldTransmission,encodeSavedSignal,busy:false,heldTX:null,activeRadio:null,page:'subghz',connectionEpoch:1,
  $:id=>id==='#subghz-hold'?button:{dataset:{name:'test.sub'}},
  encode:value=>new TextEncoder().encode(value),DataView,
  window:{addEventListener:(name,handler)=>listeners[name]=handler},
  document:{hidden:false,addEventListener:(name,handler)=>listeners[name]=handler},
  radioResult:()=>{},run:work=>pending=work(),
  link:{connected:true,command:async(category,op,payload)=>{commands.push([category,op,payload]);if(op===0x11){sent.resolve();await started.promise;}return new Uint8Array(5);}},
 });
 context.stopRadio=async()=>{if(context.activeRadio){await context.link.command(...context.activeRadio);context.activeRadio=null;}};
 vm.runInContext(implementation+'bindSubGHzHold();',context);
 button.onkeydown({key:' ',repeat:false,preventDefault(){}});
 await sent.promise;assert.equal(commands[0][1],0x11);
 listeners.blur();started.resolve();await pending;
 assert.deepEqual(commands.map(command=>command[1]),[0x11,0x0f,0x10]);
 assert.equal(new TextDecoder().decode(commands[0][2]),'test');
 assert.equal(context.activeRadio,null);assert.equal(context.heldTX.pending,false);
});

function holdButtonFixture(status = new Uint8Array(5)) {
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const implementation=source.slice(source.indexOf('function bindSubGHzHold(){'),source.indexOf('function bindInfrared(){'));
 const listeners={},commands=[],sent=deferred(),starting=deferred();
 const button={disabled:false,classList:{add(){},remove(){}},setAttribute(){},style:{},setPointerCapture(){}};
 let pending;
 const context=vm.createContext({HoldTransmission,encodeSavedSignal:()=>new Uint8Array([1]),busy:false,heldTX:null,activeRadio:null,page:'subghz',connectionEpoch:1,
  $:id=>id==='#subghz-hold'?button:{dataset:{name:'test.sub'}},DataView,
  window:{addEventListener:(name,handler)=>listeners[name]=handler},
  document:{hidden:false,addEventListener:(name,handler)=>listeners[name]=handler},
  radioResult:()=>{},run:work=>pending=work(),
  link:{connected:true,command:async(category,op)=>{commands.push(op);if(op===0x11){sent.resolve();await starting.promise;}return status;}},
 });
 context.stopRadio=async()=>{if(context.activeRadio){await context.link.command(...context.activeRadio);context.activeRadio=null;}};
 vm.runInContext(implementation+'bindSubGHzHold();',context);
 return {context,button,listeners,commands,sent,starting,get pending(){return pending;}};
}
for(const eventName of ['onpointerup','onpointercancel','onlostpointercapture','onblur','hidden']) {
 test(`actual hold release via ${eventName} drains start before stop`,async()=>{
  const fixture=holdButtonFixture();
  fixture.button.onpointerdown({button:0,pointerId:1,preventDefault(){}});
  await fixture.sent.promise;
  if(eventName==='hidden') {fixture.context.document.hidden=true;fixture.listeners.visibilitychange();}
  else fixture.button[eventName]();
  assert.deepEqual(fixture.commands,[0x11]);
  fixture.starting.resolve();await fixture.pending;
  assert.deepEqual(fixture.commands,[0x11,0x0f,0x10]);
  assert.equal(fixture.context.heldTX.pending,false);
 });
}
test('actual hold reports an unconfirmed stop and retains cleanup ownership',async()=>{
 const fixture=holdButtonFixture(Uint8Array.of(1,0,0,0,0));
 fixture.button.onkeydown({key:'Enter',repeat:false,preventDefault(){}});
 await fixture.sent.promise;fixture.button.onkeyup({key:'Enter',preventDefault(){}});
 fixture.starting.resolve();await assert.rejects(fixture.pending,/still stopping/);
 assert.equal(fixture.context.activeRadio[0],9);
 assert.equal(fixture.context.activeRadio[1],0x0f);
 assert.equal(fixture.context.heldTX.pending,false);
});
test('actual hold reports native transmission errors after acknowledged stop',async()=>{
 const fixture=holdButtonFixture(Uint8Array.of(0,7,1,0,0));
 fixture.button.onkeydown({key:'Enter',repeat:false,preventDefault(){}});
 await fixture.sent.promise;fixture.button.onkeyup({key:'Enter',preventDefault(){}});
 fixture.starting.resolve();await assert.rejects(fixture.pending,/Transmission failed \(0x107\)/);
 assert.equal(fixture.context.heldTX.pending,false);
});

test('disconnect releases the hold without sending cleanup on a dead link',async()=>{
 const fixture=holdButtonFixture();
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const handler=source.split('\n').find(line=>line.startsWith("link.addEventListener('disconnected',()=>{isIrCapturing=false;"));
 assert.ok(handler);
 let disconnected;
 fixture.context.isIrCapturing=false;
 fixture.context.link.addEventListener=(name,callback)=>{disconnected=callback;};
 vm.runInContext(handler,fixture.context);
 fixture.button.onkeydown({key:'Enter',repeat:false,preventDefault(){}});
 await fixture.sent.promise;
 fixture.context.link.connected=false;disconnected();
 fixture.starting.resolve();await fixture.pending;
 assert.deepEqual(fixture.commands,[0x11]);
 assert.equal(fixture.context.activeRadio,null);
 assert.equal(fixture.context.heldTX.pending,false);
});

for(const boundary of ['start','stop','status'])test(`hold cleanup cannot cross reconnect during ${boundary}`,async()=>{
 const fixture=holdButtonFixture();
 const original=fixture.context.link.command;let release,entered;
 const waiting=new Promise(resolve=>entered=resolve);
 fixture.context.link.command=async(...args)=>{
  if((boundary==='stop'&&args[1]===0x0f)||(boundary==='status'&&args[1]===0x10)){
   fixture.commands.push(args[1]);entered();await new Promise(resolve=>release=resolve);return new Uint8Array(5);
  }
  return original(...args);
 };
 fixture.button.onkeydown({key:'Enter',repeat:false,preventDefault(){}});
 await fixture.sent.promise;fixture.button.onkeyup({key:'Enter',preventDefault(){}});
 if(boundary!=='start'){fixture.starting.resolve();await waiting;}
 fixture.context.connectionEpoch++;
 if(boundary==='start')fixture.starting.resolve();else release();
 await fixture.pending;
 assert.deepEqual(fixture.commands,boundary==='start'?[0x11]:boundary==='stop'?[0x11,0x0f]:[0x11,0x0f,0x10]);
 assert.equal(fixture.context.heldTX.pending,false);
});
