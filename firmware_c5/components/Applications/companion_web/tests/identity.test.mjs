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
import {parseIdentity,showIdentity} from '../src/identity.mjs';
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
function snapshot(){const bytes=new Uint8Array(43);bytes[0]=1;bytes.set([0,1,2,253,254,255],1);new DataView(bytes.buffer).setUint32(7,90061,true);bytes.set(new TextEncoder().encode('<Highboy>'),11);return bytes;}
test('identity decodes actual MAC, model and uptime with exact wire bounds',()=>{
 const info=parseIdentity(snapshot());assert.deepEqual(info,{mac:'00:01:02:FD:FE:FF',model:'<Highboy>',uptime:90061});
 for(const b of [new Uint8Array(42),new Uint8Array(43),snapshot().fill(65,11)])assert.throws(()=>parseIdentity(b));
 const larger=new Uint8Array(45);larger.set(snapshot(),1);assert.deepEqual(parseIdentity(larger.subarray(1,44)),info);
});
test('identity uses text nodes and clears stale data when refresh fails',async()=>{
 let fail=false;const env=fixture(async(cat,op)=>{assert.equal(cat,0);assert.equal(op,0x79);if(fail)throw Error('Disconnected');return snapshot();});
 try{const done=showIdentity(env.link);await turn();const d=env.body.children[0];assert.equal(d.querySelector('[data-fields]').children[0].children[1].textContent,'<Highboy>');fail=true;await d.querySelector('[data-refresh]').onclick();assert.equal(d.querySelector('[data-fields]').children.length,0);assert.match(d.querySelector('[data-status]').textContent,/Disconnected/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('identity disconnect retires pending read before releasing the dialog',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showIdentity(env.link).then(()=>finished=true),d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(snapshot());await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
