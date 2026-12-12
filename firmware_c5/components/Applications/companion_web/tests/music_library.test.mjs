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
import {pickMusicLibrary} from '../src/music_library.mjs';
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

function page(entries){const bytes=[entries.length,0];for(const [name,directory=false] of entries){const text=new TextEncoder().encode(name);bytes.push(directory?1:0,0,0,0,0,text.length,...text);}return Uint8Array.from(bytes);}
test('music catalog selection carries its bounded queue',async()=>{
 const env=fixture(async(_,op,payload)=>{assert.equal(op,0x40);const path=new TextDecoder().decode(payload.subarray(5));const offset=new DataView(payload.buffer).getUint32(1,true);return offset?page([]):page([[path==='/assets'?'builtin.wav':'song.mp3']]);});
 try{const done=pickMusicLibrary(env.link);await turn();const d=env.body.children[0],rows=d.querySelector('[data-items]').children;assert.equal(rows.length,2);rows[1].onclick();const result=await done;assert.equal(result.file.path,'/assets/builtin.wav');assert.equal(result.tracks.length,2);assert.ok(d.removed);}finally{env.restore();}
});
for(const mode of ['close','disconnect'])test('music catalog '+mode+' drains in-flight listing',async()=>{
 let release;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{let settled=false;const done=pickMusicLibrary(env.link).then(value=>{settled=true;return value;});const d=env.body.children[0];if(mode==='close')d.querySelector('[data-close]').onclick();else env.link.dispatchEvent(new Event('disconnected'));assert.equal(settled,false);release(page([['late.mp3']]));assert.equal(await done,null);assert.equal(d.querySelector('[data-items]').children.length,0);}finally{env.restore();}
});
