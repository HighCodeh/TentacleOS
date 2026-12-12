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
import {parseTrace,TraceSession,showTraceroute} from '../src/lora_traceroute.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='0';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command){
 const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout,confirm:globalThis.confirm},body=new Element(),timers=new Map();let token=0;
 globalThis.confirm=()=>true;globalThis.document={body,createElement:tag=>new Element(tag)};globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=command;
 return {body,timers,link,restore(){Object.assign(globalThis,old);}};
}
const settle=async()=>{await turn();await turn();};


const snapshot=(ready=false)=>{const data=new Uint8Array(40);data[0]=1;data[1]=Number(!ready);data[2]=Number(ready);data[3]=ready?1:0;const v=new DataView(data.buffer);v.setUint32(4,0x12345678,true);if(ready)v.setUint32(8,0xABCDEF12,true);return data;};
test('traceroute validates the complete snapshot and encodes node identity little endian',async()=>{
 assert.deepEqual(parseTrace(snapshot(true),0x12345678).hops,[0xABCDEF12]);assert.throws(()=>parseTrace(snapshot(),9),/target/);
 const invalid=snapshot();invalid[3]=9;assert.throws(()=>parseTrace(invalid,0x12345678),/Invalid/);
 let sent;const session=new TraceSession({command:async(cat,op,data)=>{sent={cat,op,data};return snapshot();}},0x12345678);
 await session.start();assert.deepEqual([...sent.data],[0x78,0x56,0x34,0x12]);await assert.rejects(session.start(),/state/);
});
test('closing a traceroute waits for a pending start and can retry failed cancellation',async()=>{
 let release,fail=true;const calls=[];const session=new TraceSession({command:async(_,op)=>{calls.push(op);if(op===0x1D)return new Promise(resolve=>release=resolve);if(fail)throw Error('busy');return new Uint8Array();}},0x12345678);
 const starting=session.start();await settle();const closing=session.close();release(snapshot());await starting;await assert.rejects(closing,/busy/);assert.deepEqual(calls,[0x1D,0x1F]);fail=false;await session.close();assert.equal(session.started,false);
});
test('traceroute dialog starts only on request, displays hops and cancels on close',async()=>{
 const calls=[],env=fixture(async(_,op)=>{calls.push(op);return op===0x1E?snapshot(true):op===0x1D?snapshot():new Uint8Array();});
 try{const done=showTraceroute(env.link,{identity:Uint8Array.of(0x12,0x34,0x56,0x78),name:'Node'}),dialog=env.body.children[0];assert.equal(calls.length,0);
 await dialog.querySelector('[data-start]').onclick();assert.deepEqual(calls,[0x1D]);
 const [id,poll]=env.timers.entries().next().value;env.timers.delete(id);await poll();assert.equal(dialog.querySelector('[data-route]').children[0].textContent,'1. !ABCDEF12');
 await dialog.querySelector('[data-close]').onclick();await done;assert.equal(calls.at(-1),0x1F);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
