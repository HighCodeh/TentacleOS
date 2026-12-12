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
import {showRecorder,parseRecorder} from '../src/recorder.mjs';
class Element{
 constructor(tag){this.tag=tag;this.style={};this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 removeAttribute(name){delete this[name];}
 addEventListener(name,callback){this.listeners[name]=callback;}
 focus(){this.focused=true;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}


function fixture(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();link.connected=true;link.command=command;return {body,link,restore(){globalThis.document=old;}};}


const turn=()=>new Promise(resolve=>setImmediate(resolve));

function status({active=true,busy=false,phase=0,samples=0,position=0,path='',error=0}={}){
 const b=new Uint8Array(112),v=new DataView(b.buffer);b[0]=+active;b[1]=+busy;b[2]=phase;v.setInt32(4,error,true);v.setUint32(8,samples,true);v.setUint32(12,position,true);b.set(new TextEncoder().encode(path),28);return b;
}
test('recorder validates sliced status, bounds, phases, reserved bytes and saved paths',()=>{
 const b=status({samples:16000,path:'/sdcard/recordings/rec_001.wav'}),padded=new Uint8Array(120);padded.set(b,4);assert.equal(parseRecorder(padded.subarray(4,116)).samples,16000);
 for(const mutate of [b=>b[0]=2,b=>b[2]=7,b=>b[108]=1,b=>b.fill(65,28,108),b=>b[30]=0,b=>new DataView(b.buffer).setUint32(8,80001,true),b=>new DataView(b.buffer).setUint32(12,16001,true),b=>new DataView(b.buffer).setInt32(20,-1,true)]){const bad=b.slice();mutate(bad);assert.throws(()=>parseRecorder(bad));}
 assert.throws(()=>parseRecorder(status({path:'/sdcard/elsewhere.wav'})));
});
test('recorder opens without capturing; record, loop playback and save use native commands',async()=>{
 const calls=[];let release,samples=0;const oldConfirm=globalThis.confirm;globalThis.confirm=()=>true;
 const env=fixture(async(cat,op,payload)=>{assert.equal(cat,10);calls.push([op,payload]);if(op===0x28)return Uint8Array.of(1,0,0,0);assert.deepEqual([...payload.slice(0,4)],[1,0,0,0]);if(op===0x29){assert.equal(payload[4],3);samples=16000;}if(op===0x2a)assert.equal(payload[4],1);return status({active:op!==0x2e,samples,position:op===0x2a?8000:0,phase:op===0x2a?3:0,path:op===0x2b?'/sdcard/recordings/rec_001.wav':''});});
 try{const done=showRecorder(env.link,{wait:()=>new Promise(r=>release=r)}),d=env.body.children[0];await turn();assert.deepEqual(calls.map(x=>x[0]),[0x28,0x2d]);assert.equal(d.querySelector('[data-play]').disabled,true);
 d.querySelector('[data-record]').onclick();release();await turn();assert.equal(d.querySelector('[data-save]').disabled,false);assert.match(d.querySelector('[data-duration]').textContent,/1.00 s/);
 d.querySelector('[data-loop]').checked=true;d.querySelector('[data-play]').onclick();release();await turn();assert.equal(d.querySelector('[data-progress]').value,50);
 d.querySelector('[data-save]').onclick();release();await turn();assert.match(d.querySelector('[data-path]').textContent,/rec_001.wav/);
 d.querySelector('[data-close]').onclick();release();await done;assert.deepEqual(calls.map(x=>x[0]),[0x28,0x2d,0x29,0x2a,0x2b,0x2e]);
 }finally{globalThis.confirm=oldConfirm;env.restore();}
});
test('close while opening waits for ticket and then releases session',async()=>{
 let release;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x28)return new Promise(r=>release=r);return status({active:false,phase:6});});
 try{const done=showRecorder(env.link),d=env.body.children[0];d.querySelector('[data-close]').onclick();release(Uint8Array.of(3,0,0,0));await done;assert.deepEqual(calls,[0x28,0x2e]);assert.ok(d.removed);}finally{env.restore();}
});
for(const invalid of [false,true])test(`lost/invalid opening reply ${invalid} uses empty cleanup without reopening`,async()=>{
 const calls=[],env=fixture(async(_,op,payload)=>{calls.push(op);if(op===0x28){if(invalid)return Uint8Array.of(0);throw Error('Lost response');}assert.equal(op,0x2e);assert.equal(payload.length,0);return status({active:false,phase:6});});
 try{const done=showRecorder(env.link),d=env.body.children[0];await turn();assert.equal(d.querySelector('[data-record]').disabled,true);await d.querySelector('[data-stop]').onclick();await done;assert.deepEqual(calls,[0x28,0x2e]);}finally{env.restore();}
});
test('disconnect drains a pending response and never publishes late data',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(r=>release=r));
 try{const done=showRecorder(env.link).then(()=>finished=true),d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(Uint8Array.of(1,0,0,0));await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-duration]').textContent,undefined);}finally{env.restore();}
});
test('closing keeps retry available when cleanup transport fails',async()=>{
 let release,attempts=0;const env=fixture(async(_,op)=>{if(op===0x28)return Uint8Array.of(1,0,0,0);if(op===0x2e&&++attempts===1)throw Error('Timeout');return status({active:op!==0x2e});});
 try{const done=showRecorder(env.link,{wait:()=>new Promise(r=>release=r)}),d=env.body.children[0];await turn();d.querySelector('[data-close]').onclick();release();await turn();assert.ok(d.open);assert.equal(d.querySelector('[data-stop]').disabled,false);assert.equal(d.querySelector('[data-stop]').textContent,'Retry cleanup');await d.querySelector('[data-stop]').onclick();await done;assert.equal(attempts,2);}finally{env.restore();}
});
test('lost recording acknowledgement is never replayed and forces session cleanup',async()=>{
 let release;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x28)return Uint8Array.of(1,0,0,0);if(op===0x29)throw Error('Reply lost');return status({active:op!==0x2e});});
 try{const done=showRecorder(env.link,{wait:()=>new Promise(r=>release=r)}),d=env.body.children[0];await turn();d.querySelector('[data-record]').onclick();release();await turn();assert.equal(d.querySelector('[data-record]').disabled,true);await d.querySelector('[data-close]').onclick();await done;assert.deepEqual(calls,[0x28,0x2d,0x29,0x2e]);}finally{env.restore();}
});
test('Stop retains partial recording and makes it available for saving',async()=>{
 let release;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x28)return Uint8Array.of(1,0,0,0);if(op===0x2c)return status({samples:512});if(op===0x29)return status({busy:true,phase:2});return status({active:op!==0x2e});});
 try{const done=showRecorder(env.link,{wait:()=>new Promise(r=>release=r)}),d=env.body.children[0];await turn();d.querySelector('[data-record]').onclick();release();await turn();assert.equal(d.querySelector('[data-progress]').value,undefined);assert.equal(d.querySelector('[data-save]').disabled,true);d.querySelector('[data-stop]').onclick();release();await turn();assert.equal(d.querySelector('[data-save]').disabled,false);assert.match(d.querySelector('[data-duration]').textContent,/512 samples/);d.querySelector('[data-close]').onclick();release();await done;assert.deepEqual(calls,[0x28,0x2d,0x29,0x2c,0x2e]);}finally{env.restore();}
});

for(const action of ['accept','cancel','close','disconnect'])test(`recording replacement confirmation ${action}`,async()=>{
 let release;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x28)return Uint8Array.of(1,0,0,0);return status({active:op!==0x2e,samples:16000});});
 try{
  const done=showRecorder(env.link,{wait:()=>new Promise(resolve=>release=resolve)}),dialog=env.body.children[0];await turn();
  const pending=dialog.querySelector('[data-record]').onclick();const confirmation=env.body.children[1];assert.equal(confirmation.open,true);
  release();await turn();assert.equal(calls.at(-1),0x2d);
  if(action==='close')dialog.querySelector('[data-close]').onclick();
  if(action==='disconnect'){env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));}
  confirmation.querySelector(action==='cancel'?'[data-cancel]':'[data-accept]').onclick();await pending;
  release();await turn();assert.equal(calls.includes(0x29),action==='accept');
  if(dialog.open){dialog.querySelector('[data-close]').onclick();release();}
  await done;
 }finally{env.restore();}
});
