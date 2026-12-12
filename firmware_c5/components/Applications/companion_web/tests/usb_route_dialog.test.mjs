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
import {showUsbRoute} from '../src/usb_route.mjs';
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


const reply=()=>Uint8Array.of(1,0,0,0,0,0,0,0);
test('USB dialog can close after a failed read without switching',async()=>{
 const calls=[],env=fixture(async(c,op)=>{calls.push(op);throw Error('Disconnected');});
 try{const done=showUsbRoute(env.link),d=env.body.children[0];await turn();assert.match(d.querySelector('[data-status]').textContent,/Disconnected/);assert.equal(d.querySelector('[data-route]').textContent,'Unavailable');d.querySelector('[data-close]').onclick();await done;assert.deepEqual(calls,[0x88]);}finally{env.restore();}
});
test('Escape drains initial status before removing USB dialog',async()=>{
 let resolve;const env=fixture(()=>new Promise(r=>resolve=r));
 try{const done=showUsbRoute(env.link),d=env.body.children[0];d.listeners.cancel({preventDefault(){}});assert.ok(d.open);resolve(reply());await done;assert.ok(d.removed);}finally{env.restore();}
});
test('closing USB dialog preserves route until Companion ends',async()=>{
 const calls=[],env=fixture(async(c,op)=>{calls.push(op);return reply();});
 try{const done=showUsbRoute(env.link),d=env.body.children[0];await turn();d.querySelector('[data-close]').onclick();await done;assert.deepEqual(calls,[0x88]);assert.ok(env.link.connected);}finally{env.restore();}
});
