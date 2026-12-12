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
import {parseFlashInfo,showFlashInfo} from '../src/flash_info.mjs';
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
function snapshot(error=0){const b=new Uint8Array(21);b[0]=1;const v=new DataView(b.buffer);v.setInt32(1,error,true);if(!error){v.setBigUint64(5,3997696n,true);v.setBigUint64(13,1699840n,true);}return b;}
test('flash capacity validates bounds and errors without inventing free space',()=>{
 assert.deepEqual(parseFlashInfo(snapshot()),{error:0,total:3997696,used:1699840});assert.equal(parseFlashInfo(snapshot(259)).error,259);
 for(const b of [new Uint8Array(20),new Uint8Array(21)])assert.throws(()=>parseFlashInfo(b));
 const bad=snapshot();new DataView(bad.buffer).setBigUint64(13,3997697n,true);assert.throws(()=>parseFlashInfo(bad));
});
test('flash query uses the selector and clears capacity on failed refresh',async()=>{
 let error=0;const env=fixture(async(cat,op,payload)=>{assert.equal(cat,0);assert.equal(op,0x74);assert.deepEqual(payload,Uint8Array.of(1));return snapshot(error);});
 try{const done=showFlashInfo(env.link);await turn();const d=env.body.children[0];assert.equal(d.querySelector('[data-fields]').children[0].children[1].textContent,'assets');assert.equal(d.querySelector('[data-usage]').hidden,false);error=259;await d.querySelector('[data-refresh]').onclick();assert.match(d.querySelector('[data-status]').textContent,/query failed/);assert.ok(d.querySelector('[data-usage]').hidden);assert.equal(d.querySelector('[data-fields]').children[2].children[1].textContent,'Unavailable');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('flash query ignores late responses and drains pending work on disconnect',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showFlashInfo(env.link).then(()=>finished=true),d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(snapshot());await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
