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
import {pickCompatibleNFC} from '../src/nfc_catalog_dialog.mjs';
class Element{
 constructor(){this.children=[];this.nodes=new Map();this.listeners={};this.dataset={};}
 set innerHTML(value){this.html=value;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 append(...elements){this.children.push(...elements);}
 replaceChildren(...elements){this.children=elements;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){}
 close(){this.listeners.close?.();}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function card(){const record=new Uint8Array(50);record[33]=6;record[34]=4;record[35]=0x42;return {name:'Saved card',protocol:'Classic',uid:'42 00 00 00',record};}
function status(names=[],more=false,cursor=0){const encoded=names.map(name=>new TextEncoder().encode(name));const bytes=new Uint8Array(18+encoded.reduce((sum,name)=>sum+1+name.length,0));bytes[0]=1;bytes[2]=1;bytes[14]=names.length;bytes[15]=+more;new DataView(bytes.buffer).setUint32(10,cursor,true);let at=18;for(const name of encoded){bytes[at++]=name.length;bytes.set(name,at);at+=name.length;}return bytes;}
function setup(command){const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};const link=new EventTarget();link.connected=true;link.command=command;return {body,link,restore:()=>globalThis.document=previous};}
test('compatible selection releases catalog and returns a load choice without transmission',async()=>{
 const calls=[];const env=setup(async(c,op)=>{calls.push(op);return op===0x58?Uint8Array.of(1,0,0,0):op===0x59?status(['card.nfc']):Uint8Array.of(0);});
 try{const selected=card(),done=pickCompatibleNFC(env.link,selected),dialog=env.body.children[0];await turn();const button=dialog.querySelector('[data-files]').children[0];assert.equal(button.disabled,false);button.onclick();const result=await done;assert.equal(result.name,'card.nfc');assert.equal(result.kind,6);assert.deepEqual(result.record,selected.record);assert.deepEqual(calls,[0x58,0x59,0x5a]);assert.equal(dialog.removed,true);}finally{env.restore();}
});
test('empty catalog batches can continue, and long names cannot load',async()=>{
 let page=0;const cursors=[];const env=setup(async(c,op,p)=>{if(op===0x58){cursors.push(new DataView(p.buffer).getUint32(12,true));return Uint8Array.of(1,0,0,0);}if(op===0x59)return ++page===1?status([],true,16):status(['a'.repeat(110)]);return Uint8Array.of(0);});
 try{const done=pickCompatibleNFC(env.link,card()),dialog=env.body.children[0];await turn();assert.equal(dialog.querySelector('[data-next]').disabled,false);dialog.querySelector('[data-next]').onclick();await turn();assert.deepEqual(cursors,[0,16]);assert.equal(dialog.querySelector('[data-files]').children[0].disabled,true);dialog.querySelector('[data-close]').onclick();assert.equal(await done,null);}finally{env.restore();}
});
test('Close during a pending start waits for acknowledgement before releasing',async()=>{
 let resolve;const calls=[];const env=setup(async(c,op)=>{calls.push(op);if(op===0x58)return new Promise(r=>resolve=r);return Uint8Array.of(0);});
 try{const done=pickCompatibleNFC(env.link,card()),dialog=env.body.children[0];await turn();dialog.querySelector('[data-close]').onclick();assert.equal(dialog.removed,undefined);resolve(Uint8Array.of(1,0,0,0));assert.equal(await done,null);assert.deepEqual(calls,[0x58,0x5a]);}finally{env.restore();}
});
test('failed cleanup keeps dialog open and only permits retrying Close',async()=>{
 let valid=false;const env=setup(async(c,op)=>op===0x58?Uint8Array.of(1,0,0,0):op===0x59?status(['tag.nfc'],true,16):valid?Uint8Array.of(0):new Uint8Array(0));
 try{const done=pickCompatibleNFC(env.link,card()),dialog=env.body.children[0];await turn();dialog.querySelector('[data-close]').onclick();await turn();assert.equal(dialog.removed,undefined);assert.equal(dialog.querySelector('[data-next]').disabled,true);assert.equal(dialog.querySelector('[data-close]').disabled,false);valid=true;dialog.querySelector('[data-close]').onclick();await done;assert.equal(dialog.removed,true);}finally{env.restore();}
});
