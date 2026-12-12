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
import {parseI2cBatch,showI2cScan} from '../src/i2c_scan.mjs';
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

function batch(first,count){const b=new Uint8Array(19);b[0]=1;b[1]=first;b[2]=count;for(let i=0;i<count;i++)new DataView(b.buffer).setInt32(3+i*4,i===0?0:i===1?0x107:0x105,true);return b;}
test('I2C response validates request identity and preserves bus failures',()=>{
 assert.deepEqual(parseI2cBatch(batch(8,4),8,4).map(x=>x.error),[0,0x107,0x105,0x105]);
 assert.throws(()=>parseI2cBatch(batch(8,4),12,4));assert.throws(()=>parseI2cBatch(new Uint8Array(18),8,4));assert.throws(()=>parseI2cBatch(batch(0x77,4),0x77,4));
});
test('I2C scan covers native range and distinguishes no device from timeout',async()=>{
 const addresses=[];const env=fixture(async(c,o,p)=>{assert.equal(c,0);assert.equal(o,0x84);addresses.push(p[0]);return batch(p[0],p[1]);});
 try{const done=showI2cScan(env.link),d=env.body.children[0];assert.equal(addresses.length,0);await d.querySelector('[data-start]').onclick();assert.equal(addresses.length,28);assert.equal(addresses[27],0x74);assert.equal(d.querySelector('[data-fields]').children.length,56);assert.match(d.querySelector('[data-status]').textContent,/112\/112 checked · 28 responding · 28 errors/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('I2C cancel retains current batch and stops further probes',async()=>{
 let release,calls=0;const env=fixture(()=>{calls++;return new Promise(resolve=>release=resolve);});
 try{const done=showI2cScan(env.link),d=env.body.children[0],scan=d.querySelector('[data-start]').onclick();d.querySelector('[data-stop]').onclick();release(batch(8,4));await scan;assert.equal(calls,1);assert.match(d.querySelector('[data-status]').textContent,/Stopped · 4\/112/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('I2C disconnect drains pending request without another probe',async()=>{
 let release,finished=false,calls=0;const env=fixture(()=>{calls++;return new Promise(resolve=>release=resolve);});
 try{const done=showI2cScan(env.link).then(()=>finished=true),d=env.body.children[0],scan=d.querySelector('[data-start]').onclick();env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(batch(8,4));await scan;await done;assert.equal(calls,1);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
