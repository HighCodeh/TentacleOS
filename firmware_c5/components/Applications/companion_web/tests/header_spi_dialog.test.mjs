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
import {showHeaderSpi} from '../src/header_spi_dialog.mjs';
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
const settle=async()=>{await turn();await turn();};
function configure(dialog){dialog.querySelector('[data-clock]').value='1000000';dialog.querySelector('[data-cs]').value='9';dialog.querySelector('[data-mode]').value='0';}
test('SPI dialog is passive until reserve and transmits only on explicit action',async()=>{
 const calls=[],env=fixture(async(_,op,data)=>{calls.push([op,data]);return op===0x6c?Uint8Array.of(0xa5,0xff):op===0x6e?Uint8Array.of(0):new Uint8Array();});
 try{const done=showHeaderSpi(env.link),dialog=env.body.children[0];configure(dialog);await settle();assert.equal(calls.length,0);assert.equal(dialog.querySelector('[data-transfer]').disabled,true);dialog.querySelector('[data-open]').onclick();await settle();assert.equal(dialog.querySelector('[data-transfer]').disabled,false);dialog.querySelector('[data-tx]').value='00 FF';dialog.querySelector('[data-send]').onclick();await settle();assert.equal(dialog.querySelector('[data-rx]').textContent,'A5 FF');assert.deepEqual(calls.map(([op])=>op),[0x6b,0x6c]);dialog.querySelector('[data-release]').onclick();await settle();assert.equal(dialog.querySelector('[data-config]').disabled,false);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('SPI closing drains open and retains the dialog after cleanup failure',async()=>{
 let resolve,fail=true;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x6b)return new Promise(done=>resolve=done);if(fail)throw Error('Cleanup failed');return Uint8Array.of(0);});
 try{const done=showHeaderSpi(env.link),dialog=env.body.children[0];configure(dialog);dialog.querySelector('[data-open]').onclick();await settle();dialog.querySelector('[data-close]').onclick();await settle();assert.deepEqual(calls,[0x6b]);resolve();await settle();assert.equal(dialog.open,true);assert.match(dialog.querySelector('[data-status]').textContent,/Cleanup failed/);assert.equal(dialog.querySelector('[data-transfer]').disabled,true);fail=false;dialog.querySelector('[data-close]').onclick();await done;assert.equal(dialog.removed,true);}finally{env.restore();}
});
test('SPI disconnect prevents late transaction rendering',async()=>{
 let resolve;const env=fixture(async(_,op)=>op===0x6c?new Promise(done=>resolve=done):new Uint8Array());
 try{const done=showHeaderSpi(env.link),dialog=env.body.children[0];configure(dialog);dialog.querySelector('[data-open]').onclick();await settle();dialog.querySelector('[data-tx]').value='00';dialog.querySelector('[data-send]').onclick();await settle();env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await done;resolve(Uint8Array.of(1));await settle();assert.equal(dialog.querySelector('[data-rx]').textContent,undefined);assert.equal(dialog.removed,true);}finally{env.restore();}
});
