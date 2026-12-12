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
import {volumePayload,showPlayerVolume} from '../src/player_volume.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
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
test('volume validates range and preserves vibration',()=>{
 assert.deepEqual([...volumePayload(42,Uint8Array.of(80,1))],[42,1]);
 for(const value of [-1,101,1.5,NaN])assert.throws(()=>volumePayload(value,Uint8Array.of(80,0)));
 for(const data of [Uint8Array.of(80),Uint8Array.of(101,0),Uint8Array.of(80,2)])assert.throws(()=>volumePayload(42,data));
});
test('volume reads current vibration before saving and waits for result',async()=>{
 let reads=0;
 const env=fixture(async(_,op,payload)=>{
  if(op===0x4b)return Uint8Array.of(80,reads++?1:0);
  if(op===0x4d){assert.deepEqual([...payload],[1,42,1]);return Uint8Array.of(1,0,0,0);}
  assert.equal(op,0x66);return new Uint8Array(5);
 });
 try{const done=showPlayerVolume(env.link);await turn();const d=env.body.children[0];d.querySelector('[data-volume]').value='42';await d.querySelector('[data-save]').onclick();assert.match(d.querySelector('[data-status]').textContent,/applied and saved/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('invalid initial volume keeps editing disabled and reload recovers',async()=>{
 let reads=0;const env=fixture(async()=>reads++?Uint8Array.of(30,1):Uint8Array.of(255,1));
 try{const done=showPlayerVolume(env.link);await turn();const d=env.body.children[0];assert.equal(d.querySelector('[data-save]').disabled,true);await d.querySelector('[data-refresh]').onclick();assert.equal(d.querySelector('[data-save]').disabled,false);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
for(const mode of ['close','disconnect'])test(mode+' during fresh read prevents volume write',async()=>{
 let release,reads=0,writes=0;const env=fixture(async(_,op)=>{if(op!==0x4b){writes++;throw Error('unexpected write');}if(reads++===0)return Uint8Array.of(50,0);return new Promise(resolve=>release=resolve);});
 try{const done=showPlayerVolume(env.link);await turn();const d=env.body.children[0];d.querySelector('[data-volume]').value='20';const pending=d.querySelector('[data-save]').onclick();await turn();if(mode==='close')d.querySelector('[data-close]').onclick();else env.link.dispatchEvent(new Event('disconnected'));release(Uint8Array.of(50,1));await pending;await done;assert.equal(writes,0);assert.ok(d.removed);}finally{env.restore();}
});
test('volume save failure is visible without claiming success',async()=>{
 const env=fixture(async(_,op)=>op===0x4b?Uint8Array.of(50,0):op===0x4d?Uint8Array.of(1,0,0,0):Uint8Array.of(0,1,0,0,0));
 try{const done=showPlayerVolume(env.link);await turn();const d=env.body.children[0];d.querySelector('[data-volume]').value='30';await d.querySelector('[data-save]').onclick();assert.match(d.querySelector('[data-status]').textContent,/could not be applied or saved/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('closing after save starts drains its checked persistence result',async()=>{
 let release;const env=fixture(async(_,op)=>{if(op===0x4b)return Uint8Array.of(50,0);if(op===0x4d)return Uint8Array.of(1,0,0,0);return new Promise(resolve=>release=resolve);});
 try{let finished=false;const done=showPlayerVolume(env.link).then(()=>finished=true);await turn();const d=env.body.children[0];d.querySelector('[data-volume]').value='30';const pending=d.querySelector('[data-save]').onclick();await turn();d.querySelector('[data-close]').onclick();assert.equal(finished,false);assert.equal(d.open,true);release(new Uint8Array(5));await pending;await done;assert.ok(d.removed);}finally{env.restore();}
});
