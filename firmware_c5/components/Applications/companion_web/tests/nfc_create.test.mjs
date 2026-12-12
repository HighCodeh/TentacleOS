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
import {showNfcCreate} from '../src/nfc_create.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='0';this.checked=false;}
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

function result(running=false,state=2){const data=new Uint8Array(492);new DataView(data.buffer).setUint32(0,7,true);data[4]=Number(running);data[5]=state;data[6]=46;return data;}
test('Type 4 dialog never starts before confirmation and closes only after cleanup',async()=>{
 let stops=0;const calls=[],env=fixture(async(_,op,payload)=>{calls.push(op);if(op===0x20){assert.deepEqual([...payload],[46,1]);return Uint8Array.of(7,0,0,0);}if(op===0x22)return result(++stops===1,stops===1?1:4);return result();});
 try{
 const done=showNfcCreate(env.link),dialog=env.body.children[0];await settle();
 dialog.querySelector('[data-start]').onclick();await settle();assert.deepEqual(calls,[]);
 const confirm=dialog.querySelector('[data-confirm]');confirm.checked=true;confirm.onchange();
 dialog.querySelector('[data-start]').onclick();await settle();assert.deepEqual(calls,[0x20]);
 dialog.querySelector('[data-close]').onclick();await settle();assert.equal(dialog.open,true);
 const callback=[...env.timers.values()][0];env.timers.clear();callback();await done;
 assert.deepEqual(calls,[0x20,0x22,0x22]);assert.equal(dialog.removed,true);
 }finally{env.restore();}
});
test('Type 4 disconnect during pending start removes dialog without replay',async()=>{
 let accept;const calls=[],env=fixture(async(_,op)=>{calls.push(op);return new Promise(resolve=>accept=resolve);});
 try{
 const done=showNfcCreate(env.link),dialog=env.body.children[0];dialog.querySelector('[data-confirm]').checked=true;
 dialog.querySelector('[data-start]').onclick();await settle();env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));
 accept(Uint8Array.of(7,0,0,0));await done;assert.deepEqual(calls,[0x20]);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});

test('Type 4 failed cleanup retains the dialog and allows a checked retry',async()=>{
 let stops=0;const env=fixture(async(_,op)=>{
  if(op===0x20)return Uint8Array.of(7,0,0,0);
  if(op===0x22&&++stops===1)throw Error('Transport timed out; retry cleanup.');
  return result(false,4);
 });
 try{
  const done=showNfcCreate(env.link),dialog=env.body.children[0];
  assert.match(dialog.className,/nfc-protocol-dialog/);
  dialog.querySelector('[data-confirm]').checked=true;
  await dialog.querySelector('[data-start]').onclick();
  await dialog.querySelector('[data-close]').onclick();
  assert.equal(dialog.open,true);
  assert.equal(dialog.querySelector('[data-close]').disabled,false);
  assert.equal(dialog.querySelector('[data-stop]').disabled,false);
  assert.match(dialog.querySelector('[data-status]').textContent,/timed out/);
  await dialog.querySelector('[data-close]').onclick();await done;
  assert.equal(stops,2);assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
