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
import {parseSpeakerCatalog,parseSpeakerStatus,showSpeaker} from '../src/speaker.mjs';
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
function catalog(){const b=new Uint8Array(72);b[0]=b[1]=1;b.set(new TextEncoder().encode('Alerts'),2);b.set(new TextEncoder().encode('<Chime>'),34);const v=new DataView(b.buffer);v.setUint16(66,3,true);v.setUint32(68,600,true);return b;}
function status({pending=false,cancelled=false,error=0,note=3,count=3}={}){const b=new Uint8Array(12),v=new DataView(b.buffer);b[0]=+pending;b[1]=+cancelled;v.setInt32(2,error,true);v.setUint16(6,note,true);v.setUint16(8,count,true);return b;}
test('speaker catalog and progress enforce wire bounds',()=>{
 assert.equal(parseSpeakerCatalog(catalog()).songs[0].name,'<Chime>');assert.equal(parseSpeakerStatus(status()).count,3);
 assert.throws(()=>parseSpeakerCatalog(new Uint8Array(34)));assert.throws(()=>parseSpeakerStatus(status({note:4})));assert.throws(()=>parseSpeakerStatus(new Uint8Array(11)));
});
test('speaker lists native melodies and only plays after selection',async()=>{
 const calls=[];const env=fixture(async(cat,op,payload)=>{assert.equal(cat,10);calls.push(op);if(op===0x20)return catalog();if(op===0x21){assert.deepEqual(payload,Uint8Array.of(0,0));return Uint8Array.of(1,0,0,0);}return status();});
 try{const done=showSpeaker(env.link,{wait:async()=>{}});await turn();const d=env.body.children[0];assert.deepEqual(calls,[0x20]);assert.equal(d.querySelector('[data-song]').children[0].textContent,'<Chime>');await d.querySelector('[data-start]').onclick();assert.match(d.querySelector('[data-status]').textContent,/Playback completed/);d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('speaker close during start waits for stop acknowledgement',async()=>{
 let release;const env=fixture(async(_,op)=>{if(op===0x20)return catalog();if(op===0x21)return new Promise(resolve=>release=resolve);assert.equal(op,0x23);return status({cancelled:true,note:0});});
 try{const done=showSpeaker(env.link,{wait:async()=>{}});await turn();const d=env.body.children[0],work=d.querySelector('[data-start]').onclick();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(1,0,0,0));await work;await done;assert.ok(d.removed);}finally{env.restore();}
});
test('speaker lost start reply permits cleanup without replaying playback',async()=>{
 let starts=0;const env=fixture(async(_,op)=>{if(op===0x20)return catalog();if(op===0x21){starts++;throw Error('Lost reply');}assert.equal(op,0x23);return status({cancelled:true,note:0});});
 try{const done=showSpeaker(env.link,{wait:async()=>{}});await turn();const d=env.body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-start]').disabled,true);await d.querySelector('[data-close]').onclick();await done;assert.equal(starts,1);}finally{env.restore();}
});
test('speaker disconnect during catalog load drains the request without updating removed UI',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showSpeaker(env.link).then(()=>finished=true),d=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(catalog());await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-song]').children.length,0);}finally{env.restore();}
});
