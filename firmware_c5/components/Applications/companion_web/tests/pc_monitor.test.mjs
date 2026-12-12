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
import {parsePcSample,fetchPcSample,showPcMonitor} from '../src/pc_monitor.mjs';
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
const token='a'.repeat(43);
function sample(){const b=new Uint8Array(180),v=new DataView(b.buffer);b[0]=1;v.setUint16(2,1234,true);v.setUint16(4,5000,true);v.setUint32(8,512,true);v.setUint32(12,1024,true);v.setUint32(20,10000,true);b.set(new TextEncoder().encode('My PC'),24);b[56]=47;return b;}
const response=bytes=>new Response(bytes,{status:200});
test('PC telemetry validates counters, strings and sliced samples',()=>{
 const b=sample(),padded=new Uint8Array(190);padded.set(b,5);assert.equal(parsePcSample(padded.subarray(5,185)).cpu,12.34);
 for(const mutate of [b=>b[0]=2,b=>b[1]=1,b=>new DataView(b.buffer).setUint16(2,10001,true),b=>new DataView(b.buffer).setUint32(12,0,true),b=>b.fill(65,24,56),b=>b[30]=65]){const bad=b.slice();mutate(bad);assert.throws(()=>parsePcSample(bad));}
});
test('collector requests are loopback-only, credential-free and bounded',async()=>{
 let request;const result=await fetchPcSample(8768,token,{fetcher:async(url,options)=>{request={url,options};return response(sample());}});
 assert.equal(result.bytes.length,180);assert.equal(request.url,'http://127.0.0.1:8768/sample');assert.equal(request.options.credentials,'omit');assert.equal(request.options.redirect,'error');assert.equal(request.options.headers.Authorization,'Bearer '+token);
 for(const data of [new Uint8Array(179),new Uint8Array(181)])await assert.rejects(fetchPcSample(8768,token,{fetcher:async()=>response(data)}));
 await assert.rejects(fetchPcSample(0,token));await assert.rejects(fetchPcSample(8768,'bad'));
 await assert.rejects(fetchPcSample(8768,token,{fetcher:async()=>new Response(null,{status:401})}),/401/);
});
test('monitor publishes samples only after Start and clears readings on Stop',async()=>{
 let release;const calls=[],env=fixture(async(cat,op,data)=>{calls.push([cat,op,data]);});
 try{const done=showPcMonitor(env.link,{fetcher:async()=>response(sample()),wait:()=>new Promise(r=>release=r)}),d=env.body.children[0];await turn();assert.equal(calls.length,0);d.querySelector('[data-token]').value=token;const active=d.querySelector('[data-start]').onclick();await turn();assert.equal(calls[0][1],0x4e);assert.equal(d.querySelector('[data-cpu]').textContent,'12.3%');d.querySelector('[data-stop]').onclick();assert.equal(d.querySelector('[data-cpu]').textContent,'—');release();await active;d.querySelector('[data-close]').onclick();await done;assert.equal(d.querySelector('[data-token]').value,'');}finally{env.restore();}
});
for(const disconnected of [false,true])test(`monitor drains Highboy acknowledgement after close/disconnect ${disconnected}`,async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(r=>release=r));
 try{const done=showPcMonitor(env.link,{fetcher:async()=>response(sample())}).then(()=>finished=true),d=env.body.children[0];d.querySelector('[data-token]').value=token;const active=d.querySelector('[data-start]').onclick();await turn();if(disconnected)env.link.dispatchEvent(new Event('disconnected'));else d.querySelector('[data-close]').onclick();await turn();assert.equal(finished,false);release(new Uint8Array());await active;await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-cpu]').textContent,'—');}finally{env.restore();}
});
test('collector failure clears readings and enables an explicit retry',async()=>{
 const env=fixture(async()=>{});try{const done=showPcMonitor(env.link,{fetcher:async()=>{throw Error('Network denied');}}),d=env.body.children[0];d.querySelector('[data-token]').value=token;await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-start]').disabled,false);assert.match(d.querySelector('[data-status]').textContent,/Network denied/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('closing aborts an outstanding collector request without publishing',async()=>{
 let aborted=false,calls=0;const env=fixture(async()=>{calls++;});
 try{const done=showPcMonitor(env.link,{fetcher:async(_,options)=>new Promise((resolve,reject)=>options.signal.addEventListener('abort',()=>{aborted=true;reject(new DOMException('Aborted','AbortError'));},{once:true}))}),d=env.body.children[0];d.querySelector('[data-token]').value=token;const active=d.querySelector('[data-start]').onclick();await turn();d.querySelector('[data-close]').onclick();await active;await done;assert.equal(aborted,true);assert.equal(calls,0);assert.ok(d.removed);}finally{env.restore();}
});
