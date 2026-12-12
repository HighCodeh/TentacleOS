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
import {parseFirmwareState,showC5Status} from '../src/c5_status.mjs';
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
function snapshot(c5='1.5.0',p4='1.5.0') {const encoder=new TextEncoder(),a=encoder.encode(p4),b=encoder.encode(c5);return Uint8Array.of(255,0,1,a.length,...a,b.length,...b);}
function metrics(){const data=new Uint8Array(48);data[0]=1;data[1]=1;return data;}
test('firmware status validates framing and normalizes optional C5 terminator',()=>{
 assert.deepEqual(parseFirmwareState(snapshot('1.5.0\0')),{p4:'1.5.0',c5:'1.5.0',battery:null,charging:false});
 assert.equal(parseFirmwareState(snapshot('')).c5,'');
 const data=snapshot();for(const mutate of [b=>b[0]=101,b=>b[1]=2,b=>b[2]=0,b=>b[3]=32,b=>b[4]=0]){const bad=data.slice();mutate(bad);assert.throws(()=>parseFirmwareState(bad));}
 assert.throws(()=>parseFirmwareState(data.subarray(0,data.length-1)));assert.throws(()=>parseFirmwareState(Uint8Array.of(...data,1)));
 assert.throws(()=>parseFirmwareState(snapshot('x\ny')));
 const padded=new Uint8Array(data.length+8);padded.set(data,4);assert.equal(parseFirmwareState(padded.subarray(4,-4)).p4,'1.5.0');
});
test('C5 status queries versions and bridge without sending reset commands',async()=>{
 const calls=[],env=fixture(async(cat,op)=>{assert.equal(cat,0);calls.push(op);return op===0x46?snapshot('1.4.0'):metrics();});
 try{const done=showC5Status(env.link),d=env.body.children[0];await turn();assert.deepEqual(calls,[0x46,0x61]);const rows=d.querySelector('[data-fields]').children;assert.equal(rows[3].children[1].textContent,'Different versions');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('failed C5 refresh clears prior information',async()=>{
 let fail=false;const env=fixture(async(_,op)=>{if(fail)throw Error('Link unavailable');return op===0x46?snapshot():metrics();});
 try{const done=showC5Status(env.link),d=env.body.children[0];await turn();assert.equal(d.querySelector('[data-fields]').children.length,4);fail=true;await d.querySelector('[data-refresh]').onclick();assert.equal(d.querySelector('[data-fields]').children.length,0);assert.match(d.querySelector('[data-status]').textContent,/unavailable/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
for(const disconnected of [false,true])test(`C5 query drains late response on close/disconnect ${disconnected}`,async()=>{
 let release,finished=false;const calls=[],env=fixture(async(_,op)=>{calls.push(op);return new Promise(r=>release=r);});
 try{const done=showC5Status(env.link).then(()=>finished=true),d=env.body.children[0];if(disconnected)env.link.dispatchEvent(new Event('disconnected'));else d.querySelector('[data-close]').onclick();await turn();assert.equal(finished,false);release(snapshot());await done;assert.deepEqual(calls,[0x46]);assert.ok(d.removed);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});

for(const action of ['sync','reboot','download','console','update'])test(`C5 status closes before confirming ${action}`,async()=>{
 const calls=[],env=fixture(async(_,op)=>{calls.push(op);return op===0x46?snapshot():metrics();});
 try{const done=showC5Status(env.link),d=env.body.children[0];await turn();d.querySelector('[data-'+action+']').onclick();await turn();assert.ok(d.removed);assert.equal(env.body.children.length,2);const confirmation=env.body.children[1];assert.ok(confirmation.open);assert.deepEqual(calls,[0x46,0x61]);confirmation.querySelector('[data-close]').onclick();await done;assert.ok(confirmation.removed);}finally{env.restore();}
});

test('C5 maintenance stays disabled while a query is pending',async()=>{
 let release;const env=fixture(async(_,op)=>op===0x46?new Promise(r=>release=r):metrics());
 try{const done=showC5Status(env.link),d=env.body.children[0];assert.equal(d.querySelector('[data-reboot]').disabled,true);d.querySelector('[data-reboot]').onclick();assert.equal(env.body.children.length,1);release(snapshot());await turn();assert.equal(d.querySelector('[data-reboot]').disabled,false);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
