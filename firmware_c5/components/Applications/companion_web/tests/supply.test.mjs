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
import {parseSupply,supplyRows,showSupply} from '../src/supply.mjs';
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

function snapshot(){const b=new Uint8Array(22),v=new DataView(b.buffer);b.set([1,7,1]);for(const [i,x] of [900,850,5000,3900,4500,1400,4998].entries())v.setUint16(4+i*2,x,true);v.setUint32(18,1200,true);return b;}
test('supply distinguishes configured limits from measurements and honors validity',()=>{
 const b=snapshot(),info=parseSupply(b);assert.equal(info.input,900);assert.equal(info.effective,850);assert.equal(info.vbus,5000);assert.equal(info.boostCurrent,1400);assert.equal(info.otg,false);assert.equal(supplyRows(info)[0][1],'USB host');
 b[1]=5;assert.equal(parseSupply(b).vbus,null);assert.equal(parseSupply(b).input,900);
 b.fill(0,1,18);const stale=parseSupply(b);assert.equal(stale.valid,false);assert.equal(stale.powerGood,null);assert.equal(stale.source,null);assert.equal(stale.age,1200);assert.equal(supplyRows(stale)[0][1],'Unavailable');
 b[4]=1;assert.throws(()=>parseSupply(b));assert.throws(()=>parseSupply(snapshot().slice(1)));
});
test('supply shows cached values and clears old readings on failed refresh',async()=>{
 let fail=false;const env=fixture(async(c,o)=>{assert.equal(c,0);assert.equal(o,0x85);if(fail)throw Error('Read failed');return snapshot();});
 try{const done=showSupply(env.link);await turn();const d=env.body.children[0];assert.equal(d.querySelector('[data-fields]').children.length,15);assert.equal(d.querySelector('[data-fields]').children[0].children[1].textContent,'USB host');fail=true;await d.querySelector('[data-refresh]').onclick();assert.equal(d.querySelector('[data-fields]').children.length,0);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('supply disconnect discards late readings and drains the request',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showSupply(env.link).then(()=>finished=true),d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(snapshot());await done;assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
