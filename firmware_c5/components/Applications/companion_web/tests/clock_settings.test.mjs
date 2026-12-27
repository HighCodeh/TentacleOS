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
import {encodeClock,parseClock,showManualClock as showClock} from '../src/clock_settings.mjs';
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
test('clock preserves UTC across time zones and rejects normalized invalid dates',()=>{
 for(const value of ['2025-01-01T00:00:00','2028-02-29T12:34:56','2099-12-31T23:59:59'])assert.equal(parseClock(encodeClock(value)),value);
 assert.equal(parseClock(encodeClock('2026-12-08T12:30')),'2026-12-08T12:30:00');
 for(const value of ['2026-02-29T00:00','2025-01-01T24:00','2024-12-31T23:59','2100-01-01T00:00','2026-12-08','2026-12-08T12:00Z'])assert.throws(()=>encodeClock(value));
 assert.throws(()=>parseClock(new Uint8Array(7)));assert.throws(()=>parseClock(new Uint8Array(8)));
});
test('clock waits for persistence result and displays save error',async()=>{
 const env=fixture(async(_,op,payload)=>{if(op===0x4b)return encodeClock('2026-12-08T00:00');if(op===0x4d){assert.equal(payload[0],8);return Uint8Array.of(1,0,0,0);}assert.equal(op,0x66);return Uint8Array.of(0,1,1,0,0);});
 try{const done=showClock(env.link);await turn();const dialog=env.body.children[0];await dialog.querySelector('[data-save]').onclick();assert.match(dialog.querySelector('[data-status]').textContent,/could not be applied or saved/);assert.equal(dialog.querySelector('[data-save]').disabled,false);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('disconnect during read discards late response',async()=>{
 let release;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showClock(env.link);const dialog=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));release(encodeClock('2026-12-08T00:00'));await done;assert.ok(dialog.removed);assert.equal(dialog.querySelector('[data-clock]').value,'');}finally{env.restore();}
});
