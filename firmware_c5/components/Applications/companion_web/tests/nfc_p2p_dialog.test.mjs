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
import {showNfcP2p} from '../src/nfc_p2p.mjs';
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


const status=(state=5,running=false)=>{const b=new Uint8Array(20);b[0]=7;b[4]=1;b[5]=Number(running);b[6]=state;b[12]=128;b[16]=24;b[18]=0x81;return b;};
test('completed P2P confirms cleanup before enabling another transfer',async()=>{
 let starts=0,release;const env=fixture(async(c,op)=>{if(op===0x50){starts++;return Uint8Array.of(7,0,0,0);}if(op===0x51)return status();return new Promise(resolve=>release=resolve);});
 try{const done=showNfcP2p(env.link),d=env.body.children[0];d.querySelector('[data-payload]').value='0';d.querySelector('[data-start]').onclick();await turn();assert.equal(starts,1);assert.ok(d.querySelector('[data-start]').disabled);assert.match(d.querySelector('[data-link]').textContent,/MIU 128/);assert.equal(d.querySelector('[data-response]').textContent,'0x81');release(Uint8Array.of(0));await turn();assert.equal(d.querySelector('[data-start]').disabled,false);assert.equal(d.querySelector('[data-start]').textContent,'Send again');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('P2P Escape during startup drains start before stop and removes dialog',async()=>{
 let start,stops=0;const env=fixture(async(c,op)=>{if(op===0x50)return new Promise(resolve=>start=resolve);assert.equal(op,0x52);stops++;return Uint8Array.of(0);});
 try{const done=showNfcP2p(env.link),d=env.body.children[0];d.querySelector('[data-payload]').value='1';d.querySelector('[data-start]').onclick();await turn();let prevented=false;d.listeners.cancel({preventDefault(){prevented=true;}});await turn();assert.equal(stops,0);assert.ok(d.open);start(Uint8Array.of(7,0,0,0));await done;assert.equal(stops,1);assert.ok(prevented&&d.removed);}finally{env.restore();}
});
test('P2P failed release keeps mutations disabled and Close retry available',async()=>{
 let fail=true;const env=fixture(async(c,op)=>{if(op===0x50)return Uint8Array.of(7,0,0,0);if(op===0x51)return status(6);if(fail)throw Error('cleanup pending');return Uint8Array.of(0);});
 try{const done=showNfcP2p(env.link),d=env.body.children[0];d.querySelector('[data-payload]').value='0';d.querySelector('[data-start]').onclick();await turn();assert.ok(d.querySelector('[data-start]').disabled);assert.equal(d.querySelector('[data-close]').disabled,false);assert.match(d.querySelector('[data-status]').textContent,/cleanup pending/);fail=false;d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
