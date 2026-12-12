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
import {parseMotion,showMotion} from '../src/motion.mjs';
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
function status({pending=false,running=false,error=0}={}){const b=new Uint8Array(124),v=new DataView(b.buffer);b[0]=+pending;b[2]=+running;v.setInt32(8,error,true);v.setUint32(12,10,true);for(const o of [32,48,64])v.setFloat32(o,1,true);v.setFloat32(116,24.5,true);v.setFloat32(120,100,true);return b;}
test('Motion rejects malformed snapshots and invalid float values',()=>{
 assert.equal(parseMotion(status()).temperature,24.5);
 for(const mutate of [b=>b[2]=2,b=>b[7]=1,b=>new DataView(b.buffer).setFloat32(32,NaN,true),b=>new DataView(b.buffer).setFloat32(32,2,true)]){const b=status();mutate(b);assert.throws(()=>parseMotion(b));}
 assert.throws(()=>parseMotion(new Uint8Array(123)));
});
test('Motion starts explicitly and renders temperature, sample rate and orientation',async()=>{
 const calls=[],env=fixture(async(cat,op)=>{assert.equal(cat,0);calls.push(op);return op===0x7f?Uint8Array.of(1,0,0,0):status();});
 try{const done=showMotion(env.link),d=env.body.children[0];assert.deepEqual(calls,[]);await d.querySelector('[data-start]').onclick();assert.deepEqual(calls,[0x7f,0x80]);assert.equal(d.querySelector('[data-temperature]').textContent,'24.5 °C');assert.match(d.querySelector('[data-device]').style.transform,/matrix3d/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('Motion queues calibration between status requests',async()=>{
 let polls=0,d;const calls=[],env=fixture(async(_,op,payload)=>{calls.push(op);if(op===0x7f)return Uint8Array.of(1,0,0,0);if(op===0x82){assert.deepEqual(payload,Uint8Array.of(1,0,0,0,1));return status();}return status({pending:true,running:true});});
 try{const done=showMotion(env.link,{wait:async()=>{assert.equal(++polls,1);d.querySelector('[data-zero]').onclick();}});d=env.body.children[0];await d.querySelector('[data-start]').onclick();assert.deepEqual(calls,[0x7f,0x80,0x82]);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('Motion closes only after stopping a pending start',async()=>{
 let release;const env=fixture(async(_,op)=>{if(op===0x7f)return new Promise(resolve=>release=resolve);assert.equal(op,0x81);return status();});
 try{const done=showMotion(env.link),d=env.body.children[0],work=d.querySelector('[data-start]').onclick();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(1,0,0,0));await work;await done;assert.ok(d.removed);}finally{env.restore();}
});
test('Motion disconnect discards late start responses and drains the request',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showMotion(env.link).then(()=>finished=true),d=env.body.children[0],work=d.querySelector('[data-start]').onclick();env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(Uint8Array.of(1,0,0,0));await work;await done;assert.ok(d.removed);}finally{env.restore();}
});
