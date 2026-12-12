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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
import {parseTag,parseAntennaStatus} from '../src/rf_tags.mjs';
import {parseIdentifiedNFC,encodeIdentificationSave,showNFCIdentificationSave} from '../src/nfc_identified.mjs';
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


function capture(){const bytes=new Uint8Array(21);bytes.set([1,0,6,4,1,2,3,4]);bytes[17]=42;return parseIdentifiedNFC(bytes);}
function status(error=0){const bytes=new Uint8Array(6);new DataView(bytes.buffer).setInt32(2,error,true);return bytes;}
test('identification requires exact record and nonzero ticket, retains leading zeros',()=>{
 const bytes=new Uint8Array(21);bytes.set([1,0,6,4,0,2,3,4]);bytes[17]=42;
 assert.equal(parseIdentifiedNFC(bytes).ticket,42);
 assert.equal(Object.fromEntries(parseIdentifiedNFC(bytes).rows).UID,'00 02 03 04');
 assert.equal(parseIdentifiedNFC(Uint8Array.of(0)),null);
 for(const b of [new Uint8Array(17),new Uint8Array(22),null])assert.throws(()=>parseIdentifiedNFC(b));
 bytes[17]=0;assert.throws(()=>parseIdentifiedNFC(bytes));
});
test('save encoding binds capture ticket and checks UTF-8 byte limit',()=>{
 assert.deepEqual(encodeIdentificationSave(42,' Test '),Uint8Array.of(42,0,0,0,4,84,101,115,116));
 for(const name of ['', 'a/b','a\\b','a\n', 'á'.repeat(16)])assert.throws(()=>encodeIdentificationSave(42,name));
 for(const ticket of [0,-1,1.5,0x100000000])assert.throws(()=>encodeIdentificationSave(ticket,'Test'));
});
test('identification save waits for explicit name confirmation and successful worker completion',async()=>{
 const calls=[],env=fixture(async(category,op,data)=>{assert.equal(category,0x12);calls.push(op);if(op===0x17){assert.deepEqual(data,encodeIdentificationSave(42,'Test'));return Uint8Array.of(9,0,0,0);}assert.deepEqual(data,Uint8Array.of(9,0,0,0));return status();});
 try{const done=showNFCIdentificationSave(env.link,capture()),d=env.body.children[0];await turn();assert.equal(calls.length,0);
 d.querySelector('[data-delete]').onclick();await turn();assert.equal(calls.length,0);assert.equal(d.querySelector('[data-name]').disabled,false);
 d.querySelector('[data-name]').value='Test';d.querySelector('[data-delete]').onclick();await turn();
 assert.deepEqual(calls,[0x17,0x12]);assert.match(d.querySelector('[data-status]').textContent,/Identification saved/);
 assert.equal(d.querySelector('[data-name]').disabled,true);d.querySelector('[data-close]').onclick();await done;
 }finally{env.restore();}
});
test('name collision reports failure rather than successful save',async()=>{
 const env=fixture(async(category,op)=>op===0x17?Uint8Array.of(9,0,0,0):status(0x103));
 try{const done=showNFCIdentificationSave(env.link,capture()),d=env.body.children[0];d.querySelector('[data-name]').value='Test';d.querySelector('[data-delete]').onclick();await turn();assert.match(d.querySelector('[data-status]').textContent,/not saved/);assert.match(d.querySelector('[data-status]').textContent,/different name/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('close during save requests cleanup without resubmitting and disconnect closes the dialog',async()=>{
 let release;const calls=[],env=fixture(async(category,op)=>{calls.push(op);if(op===0x17)return new Promise(resolve=>release=resolve);return status();});
 try{const done=showNFCIdentificationSave(env.link,capture()),d=env.body.children[0];d.querySelector('[data-name]').value='Test';d.querySelector('[data-delete]').onclick();await turn();d.querySelector('[data-close]').onclick();assert.equal(d.open,true);release(Uint8Array.of(9,0,0,0));await done;assert.deepEqual(calls,[0x17,0x13]);
 const second=showNFCIdentificationSave(env.link,capture());env.link.dispatchEvent(new Event('disconnected'));await second;
 }finally{env.restore();}
});

test('production NFC read button requests ticketed identification and binds Save to that capture',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const begin=source.indexOf("  if(page==='nfc'||page==='rfid'){");
 const code=source.slice(begin,source.indexOf("  if($('#subghz-read'))",begin));
 const elements=new Map(),calls=[],saved=[];
 const $=key=>{if(!elements.has(key))elements.set(key,{value:'0',children:[],insertAdjacentHTML(){},append(node){this.children.push(node);}});return elements.get(key);};
 let release;
 const context=vm.createContext({$,connectionEpoch:1,page:'nfc',Uint8Array,Number,parseTag,parseAntennaStatus,parseIdentifiedNFC,
  document:{querySelector:()=>({insertAdjacentHTML(){}}),createElement:()=>({})},panel:()=>'',runInteractive:fn=>fn(),stopRadio:async()=>{},radioResult:()=>{},
  renderTag:(element,rows)=>{element.rows=rows;element.children=[];},showNFCIdentificationSave:async(_,capture)=>saved.push(capture),
  link:{connected:true,command:async(cat,op,data)=>{calls.push([cat,op,data]);return new Promise(resolve=>release=resolve);}}});
 vm.runInContext(code,context);
 const reply=new Uint8Array(21);reply.set([1,0,6,4,1,2,3,4]);reply[17]=42;
 const read=$('#nfc-read').onclick();await turn();assert.deepEqual(calls[0].slice(0,2),[0x12,0x06]);release(reply);await read;
 const button=$('#tag-details').children[0];assert.equal(button.textContent,'Save identification');await button.onclick();assert.equal(saved[0].ticket,42);
 const pending=$('#nfc-read').onclick();await turn();assert.equal($('#tag-details').children.length,0);
 elements.set('#rf-state',{});release(reply);await pending;assert.equal($('#tag-details').children.length,0);
 await button.onclick();assert.equal(saved.length,1);
});
