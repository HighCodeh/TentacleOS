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
import {showWiFiRegion} from '../src/wifi_region_dialog.mjs';
class Element {
 constructor(){this.children=[];this.nodes=new Map();this.listeners={};this.classList={add(){},remove(){}};this.value='';}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 addEventListener(name,fn){this.listeners[name]=fn;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const settle=()=>new Promise(resolve=>setImmediate(resolve));
const state=(code='BR',policy=1)=>Uint8Array.of(1,...new TextEncoder().encode(code),policy,1,13,0xfe,0xff,0xef,3);
const catalog=Uint8Array.of(1,2,2,66,82,6,...new TextEncoder().encode('Brazil'),85,83,13,...new TextEncoder().encode('United States'));
function setup(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};const link=new EventTarget();link.command=command;const done=showWiFiRegion(link),dialog=body.children[0];return{link,done,dialog,$:s=>dialog.querySelector(s),restore:()=>{globalThis.document=old;}};}
const submit=env=>env.$('form').onsubmit({preventDefault(){}});
test('region form reads device catalog, applies once and verifies before success',async()=>{
 const calls=[];let release;const env=setup(async(cat,op,data)=>{calls.push(op);if(op===0x6a)return catalog;if(op===0x68)return state();assert.equal(new TextDecoder().decode(data),'US');return new Promise(resolve=>{release=resolve;});});
 try{await settle();assert.deepEqual(calls,[0x6a,0x68]);assert.equal(env.$('[data-region]').value,'BR');assert.match(env.$('[data-channels]').textContent,/161/);env.$('[data-region]').value='US';submit(env);submit(env);assert.equal(env.$('[data-fields]').disabled,true);assert.deepEqual(calls,[0x6a,0x68,0x69]);release(state('US'));await settle();assert.match(env.$('[data-status]').textContent,/applied and saved/);env.dialog.close();await env.done;}finally{env.restore();}
});
test('failed readback stays visible and refresh does not retry SET',async()=>{
 const calls=[];const env=setup(async(_,op)=>{calls.push(op);return op===0x6a?catalog:op===0x69?state('US'):state();});
 try{await settle();submit(env);await settle();assert.match(env.$('[data-status]').textContent,/not confirmed/);env.$('[data-refresh]').onclick();await settle();assert.deepEqual(calls,[0x6a,0x68,0x69,0x6a,0x68]);env.$('[data-region]').value='ZZ';submit(env);await settle();assert.match(env.$('[data-status]').textContent,/supported/);assert.equal(calls.length,5);env.dialog.close();await env.done;}finally{env.restore();}
});
for(const phase of ['catalog','get','set'])for(const action of ['close','disconnect'])test(`${action} during ${phase} drains work and ignores late replies`,async()=>{
 const calls=[];let release;const blocked={catalog:0x6a,get:0x68,set:0x69}[phase];const env=setup(async(_,op)=>{calls.push(op);if(op===blocked)return new Promise(resolve=>{release=resolve;});return op===0x6a?catalog:state();});
 try{await settle();if(phase==='set'){submit(env);await settle();}let ended=false;env.done.then(()=>{ended=true;});const status=env.$('[data-status]').textContent;if(action==='close')env.dialog.close();else env.link.dispatchEvent(new Event('disconnected'));await settle();assert.equal(ended,false);assert.equal(env.dialog.removed,true);release(phase==='catalog'?catalog:state());await env.done;assert.equal(env.$('[data-status]').textContent,status);assert.deepEqual(calls,phase==='catalog'?[0x6a]:phase==='get'?[0x6a,0x68]:[0x6a,0x68,0x69]);}finally{env.restore();}
});
test('catalog failure disables applying and permits a read-only retry',async()=>{
 let fail=true;const env=setup(async(_,op)=>{if(fail)throw new Error('unavailable');return op===0x6a?catalog:state();});
 try{await settle();assert.equal(env.$('[data-fields]').disabled,true);assert.match(env.$('[data-status]').textContent,/unavailable/);fail=false;env.$('[data-refresh]').onclick();await settle();assert.equal(env.$('[data-fields]').disabled,false);env.dialog.close();await env.done;}finally{env.restore();}
});
