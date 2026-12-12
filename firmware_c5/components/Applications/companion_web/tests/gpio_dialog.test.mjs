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
import {showGpio} from '../src/gpio_dialog.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='0';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command){
 const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout,confirm:globalThis.confirm},body=new Element(),timers=new Map();let token=0;
 globalThis.confirm=()=>true;globalThis.document={body,createElement:tag=>new Element(tag)};globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=command;
 return {body,timers,link,restore(){Object.assign(globalThis,old);}};
}
function info(pin,owned=false,mode=0){const data=new Uint8Array(98);data.set([1,pin,pin===13?12:255,pin===13?0:7,Number(pin===13),owned?mode:255,owned?0:255,255,owned?0:255,Number(owned)]);data.set(new TextEncoder().encode(pin===13?'GPIO12':'GND'),10);return data;}
const settle=async()=>{await turn();await turn();};
test('GPIO map is passive and reserves only on explicit action',async()=>{
 let owned=false,mode=0;const calls=[],env=fixture(async(_,op,data)=>{calls.push(op);if(op===0x67)return info(data[0],owned,mode);if(op===0x68)owned=true;if(op===0x69)mode=data[2];if(op===0x6a){owned=false;return Uint8Array.of(0);}});
 try{const done=showGpio(env.link),dialog=env.body.children[0];await settle();assert.equal(calls.length,18);assert(calls.every(op=>op===0x67));assert.equal(dialog.querySelector('[data-pins]').children.length,18);assert.equal(dialog.querySelector('[data-controls]').disabled,true);
 dialog.querySelector('[data-reserve]').onclick();await settle();assert(owned);assert.equal(dialog.querySelector('[data-controls]').disabled,false);assert.equal(dialog.querySelector('[data-high]').disabled,true);
 dialog.querySelector('[data-mode]').value='1';dialog.querySelector('[data-apply]').onclick();await settle();assert.equal(dialog.querySelector('[data-high]').disabled,false);dialog.querySelector('[data-release]').onclick();await settle();assert.equal(owned,false);assert.equal(env.timers.size,0);dialog.querySelector('[data-close]').onclick();await done;
 }finally{env.restore();}
});
test('GPIO close drains opening and retry retains failed cleanup',async()=>{
 let release,fail=true;const calls=[],env=fixture(async(_,op,data)=>{calls.push(op);if(op===0x67)return info(data[0]);if(op===0x68)return new Promise(resolve=>release=resolve);if(op===0x6a){if(fail)throw new Error('Cleanup failed');return Uint8Array.of(0);}});
 try{const done=showGpio(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('[data-reserve]').onclick();await settle();dialog.querySelector('[data-close]').onclick();await settle();assert.equal(calls.at(-1),0x68);release();await settle();assert.equal(dialog.open,true);assert.match(dialog.querySelector('[data-status]').textContent,/Cleanup failed/);assert.equal(dialog.querySelector('[data-close]').disabled,false);assert.equal(env.timers.size,0);fail=false;dialog.querySelector('[data-close]').onclick();await done;assert.equal(dialog.removed,true);}finally{env.restore();}
});
test('GPIO disconnect removes the dialog and scheduled input polling',async()=>{
 let owned=false;const env=fixture(async(_,op,data)=>{if(op===0x68)owned=true;if(op===0x67)return info(data[0],owned);});
 try{const done=showGpio(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('[data-reserve]').onclick();await settle();assert.equal(env.timers.size,1);env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await done;assert.equal(env.timers.size,0);assert.equal(dialog.removed,true);}finally{env.restore();}
});

test('GPIO disconnect drains pending reserve without issuing a late info command',async()=>{
 let release;const calls=[],env=fixture(async(_,op,data)=>{calls.push(op);if(op===0x67)return info(data[0]);if(op===0x68)return new Promise(resolve=>release=resolve);});
 try{
  let finished=false;const done=showGpio(env.link).then(()=>finished=true),dialog=env.body.children[0];await settle();
  dialog.querySelector('[data-reserve]').onclick();await settle();assert.equal(calls.at(-1),0x68);
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await settle();assert.ok(dialog.removed);assert.equal(finished,false);
  release();await done;assert.equal(calls.at(-1),0x68);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
test('GPIO disconnect drains a cleanup command before returning to navigation',async()=>{
 let release;const env=fixture(async(_,op,data)=>{if(op===0x67)return info(data[0],true);if(op===0x6a)return new Promise(resolve=>release=resolve);});
 try{
  let finished=false;const done=showGpio(env.link).then(()=>finished=true),dialog=env.body.children[0];await settle();
  dialog.querySelector('[data-reserve]').onclick();await settle();dialog.querySelector('[data-close]').onclick();await settle();
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await settle();assert.equal(finished,false);
  release(Uint8Array.of(0));await done;assert.ok(dialog.removed);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
