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
import {showNfcConfig} from '../src/nfc_config.mjs';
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


const reply=(flags=3)=>{const b=new Uint8Array(32);b[0]=7;b[4]=1;b[5]=flags;return b;};
test('NFC Escape during start waits for radio cleanup',async()=>{
 let started,stopped;const calls=[];
 const env=fixture(async(c,op)=>{calls.push(op);if(op===0x40)return new Promise(resolve=>started=resolve);if(op===0x42)return new Uint8Array();if(op===0x41)return new Promise(resolve=>stopped=resolve);throw Error('Unexpected command');});
 try{const done=showNfcConfig(env.link),d=env.body.children[0];await turn();d.listeners.cancel({preventDefault(){}});assert.ok(d.open);started(Uint8Array.of(7,0,0,0));await turn();assert.ok(d.open);stopped(reply(0));await done;assert.ok(d.removed);assert.deepEqual(calls,[0x40,0x42,0x41]);}finally{env.restore();}
});
test('NFC status failure disables mutations until a confirmed refresh',async()=>{
 let fail=false,closing=false;const env=fixture(async(c,op)=>{if(op===0x40)return Uint8Array.of(7,0,0,0);if(op===0x42){closing=true;return new Uint8Array();}if(fail&&!closing)throw Error('Status unavailable');return reply(closing?0:3);});
 try{const done=showNfcConfig(env.link),d=env.body.children[0];await turn();assert.equal(d.querySelector('[data-field-on]').disabled,false);fail=true;d.querySelector('[data-refresh]').onclick();await turn();assert.equal(d.querySelector('[data-field-on]').disabled,true);assert.equal(d.querySelector('[data-field]').textContent,'Unknown');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('failed NFC close keeps dialog and permits cleanup retry only',async()=>{
 let stops=0;const env=fixture(async(c,op)=>{if(op===0x40)return Uint8Array.of(7,0,0,0);if(op===0x42){if(++stops===1)throw Error('Stop unavailable');return new Uint8Array();}return reply(stops>1?0:3);});
 try{const done=showNfcConfig(env.link),d=env.body.children[0];await turn();d.querySelector('[data-close]').onclick();await turn();assert.ok(d.open);assert.equal(d.querySelector('[data-close]').disabled,false);assert.equal(d.querySelector('[data-field-on]').disabled,true);d.querySelector('[data-close]').onclick();await done;assert.equal(stops,2);}finally{env.restore();}
});
