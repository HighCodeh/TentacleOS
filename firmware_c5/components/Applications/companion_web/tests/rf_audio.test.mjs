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
import {parseRfAudio,showRfAudio} from '../src/rf_audio.mjs';
class Element{
 constructor(tag){this.tag=tag;this.style={};this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 focus(){this.focused=true;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}


function fixture(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();link.connected=true;link.command=command;return {body,link,restore(){globalThis.document=old;}};}


const turn=()=>new Promise(resolve=>setImmediate(resolve));
function status({pending=false,cancelled=false,phase=4,error=0,cleanup=0,live=true}={}){const b=new Uint8Array(96),v=new DataView(b.buffer);b[0]=+pending;b[1]=+cancelled;b[2]=phase;b[3]=+live;b[4]=1;v.setInt16(6,-145,true);v.setInt32(8,error,true);v.setInt32(12,cleanup,true);v.setUint32(16,4000,true);v.setUint32(20,8000,true);v.setUint32(24,100,true);v.setUint32(48,2000,true);b.set(new TextEncoder().encode('Voice'),60);return b;}
test('RF Audio validates binary bounds, flags, name and sample progress',()=>{
 const original=status(),padded=new Uint8Array(104);padded.set(original,4);const value=parseRfAudio(padded.subarray(4,100));assert.equal(value.name,'Voice');assert.equal(value.received,4000);assert.equal(value.played,2000);assert.equal(value.rssi,-72.5);
 for(const mutate of [b=>b[0]=2,b=>b[2]=7,b=>b[5]=1,b=>b[95]=1,b=>b.fill(65,60,93),b=>new DataView(b.buffer).setUint32(20,64001,true),b=>new DataView(b.buffer).setUint32(48,8001,true)]){const b=status();mutate(b);assert.throws(()=>parseRfAudio(b));}
 assert.throws(()=>parseRfAudio(original.slice(1)));
});
for(const mode of ['0','1'])test(`RF Audio mode ${mode} starts explicitly and displays receipt/playback separately`,async()=>{
 const calls=[],env=fixture(async(cat,op,payload)=>{assert.equal(cat,9);calls.push(op);if(op===0x15){assert.equal(payload[0],Number(mode));return Uint8Array.of(7,0,0,0);}assert.deepEqual([...payload],[7,0,0,0]);return status({live:mode==='1'});});
 try{const done=showRfAudio(env.link),d=env.body.children[0];assert.deepEqual(calls,[]);d.querySelector('[data-mode]').value=mode;await d.querySelector('[data-start]').onclick();assert.deepEqual(calls,[0x15,0x16]);assert.equal(d.querySelector('[data-rx]').value,50);assert.equal(d.querySelector('[data-play]').value,25);assert.equal(d.querySelector('[data-name]').textContent,'Voice');assert.equal(d.querySelector('[data-fields]').children.length,11);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('closing RF Audio during start drains the start and stop acknowledgement',async()=>{
 let release;const env=fixture(async(_,op,payload)=>{if(op===0x15)return new Promise(resolve=>release=resolve);assert.equal(op,0x17);assert.equal(payload.length,0);return status({cancelled:true});});
 try{const done=showRfAudio(env.link),d=env.body.children[0],work=d.querySelector('[data-start]').onclick();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(1,0,0,0));await work;await done;assert.ok(d.removed);}finally{env.restore();}
});
test('lost RF Audio start reply keeps cleanup available without a second start',async()=>{
 let starts=0;const env=fixture(async(_,op)=>{if(op===0x15){starts++;throw Error('Lost reply');}assert.equal(op,0x17);return status({cancelled:true});});
 try{const done=showRfAudio(env.link),d=env.body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-start]').disabled,true);await d.querySelector('[data-close]').onclick();await done;assert.equal(starts,1);}finally{env.restore();}
});
test('RF Audio disconnect drains pending request without displaying late samples',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showRfAudio(env.link).then(()=>finished=true),d=env.body.children[0],work=d.querySelector('[data-start]').onclick();env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(Uint8Array.of(1,0,0,0));await work;await done;assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
test('RF Audio waits through cleanup failure and permits retry after operation error',async()=>{
 let polls=0;const env=fixture(async(_,op)=>op===0x15?Uint8Array.of(1,0,0,0):++polls===1?status({pending:true,phase:6,cleanup:0x107}):status({phase:5,error:0x107}));
 try{const done=showRfAudio(env.link,{wait:async()=>{}}),d=env.body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(polls,2);assert.match(d.querySelector('[data-status]').textContent,/0107/);assert.equal(d.querySelector('[data-start]').disabled,false);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
