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
import {parseStorageInfo,showStorageInfo} from '../src/storage_info.mjs';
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
function snapshot(){const b=new Uint8Array(58);b[0]=b[1]=1;const v=new DataView(b.buffer);v.setBigUint64(6,1000000000000n,true);v.setBigUint64(14,200000000000n,true);b.set(new TextEncoder().encode('<card>'),22);b.set(new TextEncoder().encode('exFAT'),46);return b;}
test('storage preserves large capacities and rejects corrupt snapshots',()=>{
 const info=parseStorageInfo(snapshot());assert.equal(info.total,1000000000000);assert.equal(info.used,200000000000);assert.equal(info.name,'<card>');
 for(const bytes of [new Uint8Array(57),new Uint8Array(58)])assert.throws(()=>parseStorageInfo(bytes));
 const bad=snapshot();new DataView(bad.buffer).setBigUint64(14,1000000000001n,true);assert.throws(()=>parseStorageInfo(bad));
});
test('storage reports capacity failure without presenting an empty card',async()=>{
 let fail=false;const env=fixture(async(cat,op)=>{assert.equal(cat,0);assert.equal(op,0x74);const b=snapshot();if(fail){new DataView(b.buffer).setInt32(2,257,true);b.fill(0,6,22);}return b;});
 try{const done=showStorageInfo(env.link);await turn();const d=env.body.children[0];assert.equal(d.querySelector('[data-fields]').children[1].children[1].textContent,'<card>');fail=true;await d.querySelector('[data-refresh]').onclick();assert.match(d.querySelector('[data-status]').textContent,/capacity query failed/);assert.ok(d.querySelector('[data-usage]').hidden);assert.equal(d.querySelector('[data-refresh]').disabled,false);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('storage ignores response after disconnect',async()=>{
 let release;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showStorageInfo(env.link);const d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));release(snapshot());await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
