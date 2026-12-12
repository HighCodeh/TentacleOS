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
import {parsePowerRegisters,showPowerRegisters} from '../src/power_registers.mjs';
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
function snapshot(){const bytes=new Uint8Array(27);bytes[0]=1;bytes[5]=21;bytes[22]=64;return bytes;}
test('register parser requires complete snapshots and reports transport errors',()=>{
 const info=parsePowerRegisters(snapshot());assert.equal(info.registers.length,21);assert.ok(Math.abs(info.ts-50.76)<1e-10);
 for(const b of [new Uint8Array(26),new Uint8Array(27)])assert.throws(()=>parsePowerRegisters(b));
 const b=snapshot();b[5]=0;new DataView(b.buffer).setInt32(1,0x107,true);assert.throws(()=>parsePowerRegisters(b),/0x107/);
});
test('register display clears stale values after a failed refresh',async()=>{
 let fail=false;const env=fixture(async(cat,op)=>{assert.equal(cat,0);assert.equal(op,0x83);if(fail)throw Error('Read failed');return snapshot();});
 try{const done=showPowerRegisters(env.link);await turn();const d=env.body.children[0];assert.equal(d.querySelector('[data-fields]').children.length,22);assert.match(d.querySelector('[data-fields]').children[0].children[1].textContent,/50.760%/);fail=true;await d.querySelector('[data-refresh]').onclick();assert.equal(d.querySelector('[data-fields]').children.length,0);assert.match(d.querySelector('[data-status]').textContent,/Read failed/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('register disconnect waits for pending query and discards late output',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showPowerRegisters(env.link).then(()=>finished=true),d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(snapshot());await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
