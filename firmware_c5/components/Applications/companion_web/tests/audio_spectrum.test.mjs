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
import {parseAudioSpectrum,showAudioSpectrum} from '../src/audio_spectrum.mjs';
class Element{
 constructor(tag){this.tag=tag;this.style={};this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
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
function status({pending=false,cancelled=false,error=0,sequence=1,cleanup=false}={}){const b=new Uint8Array(62),v=new DataView(b.buffer);b[0]=+pending;b[1]=+cancelled;b[13]=+cleanup;v.setInt32(2,error,true);v.setUint32(6,sequence,true);v.setInt16(10,-1234,true);v.setUint16(14,500,true);return b;}
test('audio spectrum validates frame size, bands, flags and level',()=>{
 assert.equal(parseAudioSpectrum(status()).bands[0],.5);assert.equal(parseAudioSpectrum(status()).peak,-12.34);
 for(const mutate of [b=>b[0]=2,b=>b[13]=2,b=>new DataView(b.buffer).setUint16(14,1001,true),b=>new DataView(b.buffer).setInt16(10,1,true)]){const b=status();mutate(b);assert.throws(()=>parseAudioSpectrum(b));}
 assert.throws(()=>parseAudioSpectrum(new Uint8Array(61)));
});
test('audio spectrum opens without capturing and renders native samples after Start',async()=>{
 const calls=[],env=fixture(async(cat,op)=>{assert.equal(cat,10);calls.push(op);return op===0x24?Uint8Array.of(1,0,0,0):status();});
 try{const done=showAudioSpectrum(env.link),d=env.body.children[0];assert.deepEqual(calls,[]);assert.equal(d.querySelector('[data-bars]').children.length,24);await d.querySelector('[data-start]').onclick();assert.deepEqual(calls,[0x24,0x25]);assert.equal(d.querySelector('[data-bars]').children[0].style.height,'50%');assert.equal(d.querySelector('[data-peak]').textContent,'-12.3 dBFS');d.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('closing during pending capture start waits for stop confirmation',async()=>{
 let release;const env=fixture(async(_,op)=>{if(op===0x24)return new Promise(resolve=>release=resolve);assert.equal(op,0x26);return status({cancelled:true});});
 try{const done=showAudioSpectrum(env.link),d=env.body.children[0],work=d.querySelector('[data-start]').onclick();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(Uint8Array.of(1,0,0,0));await work;await done;assert.ok(d.removed);}finally{env.restore();}
});
test('lost capture start reply permits cleanup but never automatically restarts',async()=>{
 let starts=0;const env=fixture(async(_,op)=>{if(op===0x24){starts++;throw Error('Lost reply');}assert.equal(op,0x26);return status({cancelled:true});});
 try{const done=showAudioSpectrum(env.link),d=env.body.children[0];await d.querySelector('[data-start]').onclick();assert.equal(d.querySelector('[data-start]').disabled,true);await d.querySelector('[data-close]').onclick();await done;assert.equal(starts,1);}finally{env.restore();}
});
test('disconnect waits for the current request and discards its samples',async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showAudioSpectrum(env.link).then(()=>finished=true),d=env.body.children[0],work=d.querySelector('[data-start]').onclick();env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(Uint8Array.of(1,0,0,0));await work;await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-peak]').textContent,'—');}finally{env.restore();}
});
