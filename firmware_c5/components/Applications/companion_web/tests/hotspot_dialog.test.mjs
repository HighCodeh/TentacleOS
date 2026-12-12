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
import {showHotspotSettings} from '../src/hotspot_dialog.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='0';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 focus(){}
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
function info(){const data=new Uint8Array(53);data.set([1,7,4,1,1]);data.set(new TextEncoder().encode('192.168.4.1'),5);data.set(new TextEncoder().encode('Highboy'),21);return data;}
test('Hotspot form reads saved preferences and confirms persistence before success',async()=>{
 let saved;const calls=[],env=fixture(async(_,op,data)=>{calls.push(op);if(op===0x77)return info();if(op===0x78){saved=data;return Uint8Array.of(1,0,0,0);}return new Uint8Array(6);});
 try{const done=showHotspotSettings(env.link),dialog=env.body.children[0];await settle();assert.deepEqual(calls,[0x77]);assert.equal(dialog.querySelector('[data-password]').disabled,true);assert.equal(dialog.querySelector('[data-ssid]').value,'Highboy');dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();assert.deepEqual(calls,[0x77,0x78,0x79]);assert.equal(saved[0],0);assert.equal(saved[3],0);assert.match(dialog.querySelector('[data-status]').textContent,/Saved. Restart/);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('Hotspot closing during save prevents further status polling and late rendering',async()=>{
 let resolve;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x77)return info();return new Promise(done=>resolve=done);});
 try{const done=showHotspotSettings(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();dialog.querySelector('[data-close]').onclick();await done;resolve(Uint8Array.of(1,0,0,0));await settle();assert.deepEqual(calls,[0x77,0x78]);assert.equal(dialog.removed,true);assert.equal(dialog.querySelector('[data-password]').value,'');}finally{env.restore();}
});

for(const action of ['accept','cancel','close','disconnect'])test(`open hotspot confirmation ${action}`,async()=>{
 const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x77)return info();if(op===0x78)return Uint8Array.of(1,0,0,0);return new Uint8Array(6);});
 try{
  const done=showHotspotSettings(env.link),dialog=env.body.children[0];await settle();
  dialog.querySelector('[data-security]').value='2';dialog.querySelector('form').onsubmit({preventDefault(){}});await settle();
  assert.deepEqual(calls,[0x77]);const confirmation=env.body.children[1];assert.equal(confirmation.open,true);
  if(action==='close')dialog.close();
  if(action==='disconnect'){env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));}
  confirmation.querySelector(action==='cancel'?'[data-cancel]':'[data-accept]').onclick();await settle();
  assert.deepEqual(calls,action==='accept'?[0x77,0x78,0x79]:[0x77]);
  dialog.close();await done;
 }finally{env.restore();}
});
