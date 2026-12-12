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
import {showNfcDictionary} from '../src/nfc_dictionary.mjs';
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


const status=()=>{const b=new Uint8Array(12);b[0]=7;b[6]=20;return b;};
const page=first=>{const count=Math.min(16,20-first),b=new Uint8Array(8+count*6);b[0]=7;b[4]=first;b[6]=count;return b;};
test('dictionary failed navigation preserves confirmed page and can retry',async()=>{
 let failed=false;const env=fixture(async(c,op,p)=>{if(op===0x48)return Uint8Array.of(7,0,0,0);if(op===0x49)return status();if(op===0x4a)return Uint8Array.of(0);if(p[4]===16&&!failed){failed=true;throw Error('Read failed');}return page(p[4]);});
 try{const done=showNfcDictionary(env.link),d=env.body.children[0];await turn();assert.equal(d.querySelector('[data-page]').textContent,'1–16 / 20');d.querySelector('[data-next]').onclick();await turn();assert.equal(d.querySelector('[data-page]').textContent,'1–16 / 20');d.querySelector('[data-next]').onclick();await turn();assert.equal(d.querySelector('[data-page]').textContent,'17–20 / 20');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('dictionary close drains a pending add and clears the input',async()=>{
 let added,stops=0;const env=fixture(async(c,op,p)=>{if(op===0x48)return Uint8Array.of(7,0,0,0);if(op===0x49)return status();if(op===0x4b)return page(p[4]);if(op===0x4c)return new Promise(resolve=>added=resolve);stops++;return Uint8Array.of(0);});
 try{const done=showNfcDictionary(env.link),d=env.body.children[0];await turn();d.querySelector('[data-key]').value='001122334455';d.querySelector('[data-add]').onclick();await turn();d.querySelector('[data-close]').onclick();await turn();assert.ok(d.open);assert.equal(stops,0);assert.equal(d.querySelector('[data-key]').value,'');added(new Uint8Array());await done;assert.equal(stops,1);}finally{env.restore();}
});
test('dictionary malformed input never reaches add command',async()=>{
 let additions=0;const env=fixture(async(c,op,p)=>{if(op===0x48)return Uint8Array.of(7,0,0,0);if(op===0x49)return status();if(op===0x4b)return page(p[4]);if(op===0x4c)additions++;return Uint8Array.of(0);});
 try{const done=showNfcDictionary(env.link),d=env.body.children[0];await turn();d.querySelector('[data-key]').value='xyz';d.querySelector('[data-add]').onclick();await turn();assert.equal(additions,0);assert.match(d.querySelector('[data-status]').textContent,/12 hexadecimal/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
