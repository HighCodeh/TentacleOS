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
import {encodeDirectMessage,showLoRaMessage,parsePeerKey} from '../src/lora_message.mjs';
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
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command){
 const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout,confirm:globalThis.confirm},body=new Element(),timers=new Map();let token=0;
 globalThis.confirm=()=>true;globalThis.document={body,createElement:tag=>new Element(tag)};globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=(cat,op,data)=>op===0x20?Promise.resolve(new Uint8Array(33)):command(cat,op,data);
 return {body,timers,link,restore(){Object.assign(globalThis,old);}};
}
const settle=async()=>{await turn();await turn();};


const node={name:'Node <unsafe>',identity:Uint8Array.of(1,2,3,4)};
const submit={preventDefault(){}};
test('direct message validates UTF-8 bytes, NUL and identity without changing the destination',()=>{
 const data=encodeDirectMessage(node.identity,'á'.repeat(79)+'x');assert.equal(data.length,164);assert.deepEqual([...data.slice(0,5)],[4,1,2,3,4]);
 assert.throws(()=>encodeDirectMessage(node.identity,'á'.repeat(80)),/UTF-8/);
 assert.throws(()=>encodeDirectMessage(node.identity,'x\0y'),/null/);
 assert.throws(()=>encodeDirectMessage(new Uint8Array(5),'test'),/recipient/);
});
test('composer opens without transmission and queues exactly once with visible status',async()=>{
 const calls=[],env=fixture(async(...args)=>{calls.push(args);return new Uint8Array();});
 try{const done=showLoRaMessage(env.link,node),dialog=env.body.children[0],text=dialog.querySelector('[data-text]');assert.equal(calls.length,0);assert.equal(dialog.querySelector('[data-recipient]').textContent,node.name);assert.ok(dialog.querySelector('[data-send]').disabled);
 await settle();text.value='Olá';text.oninput();assert.equal(dialog.querySelector('[data-count]').textContent,'4 / 159 bytes');
 await dialog.querySelector('[data-form]').onsubmit(submit);await dialog.querySelector('[data-form]').onsubmit(submit);assert.equal(calls.length,1);assert.equal(calls[0][1],0x16);assert.match(dialog.querySelector('[data-status]').textContent,/queued/);assert.ok(dialog.querySelector('[data-send]').disabled);
 dialog.querySelector('[data-close]').onclick();assert.equal(await done,true);
 }finally{env.restore();}
});
test('closing while submitting does not resend or update detached UI',async()=>{
 let release,calls=0;const env=fixture(()=>{calls++;return new Promise(resolve=>release=resolve);});
 try{const done=showLoRaMessage(env.link,node),dialog=env.body.children[0];await settle();dialog.querySelector('[data-text]').value='hello';const pending=dialog.querySelector('[data-form]').onsubmit(submit);await dialog.querySelector('[data-form]').onsubmit(submit);assert.equal(calls,1);
 let finished=false;done.then(()=>finished=true);dialog.querySelector('[data-close]').onclick();await turn();assert.equal(finished,false);assert.equal(dialog.open,true);const before=dialog.querySelector('[data-status]').textContent;release(new Uint8Array());await pending;assert.equal(await done,true);assert.equal(dialog.removed,true);assert.equal(dialog.querySelector('[data-status]').textContent,before);
 }finally{env.restore();}
});
test('unconfirmed sends retain the draft and disconnect closes the composer',async()=>{
 const env=fixture(async()=>{throw Error('timeout');});
 try{const done=showLoRaMessage(env.link,node),dialog=env.body.children[0];await settle();dialog.querySelector('[data-text]').value='hello';await dialog.querySelector('[data-form]').onsubmit(submit);assert.equal(dialog.querySelector('[data-text]').value,'hello');assert.match(dialog.querySelector('[data-status]').textContent,/not confirmed/);
 env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await done;assert.ok(dialog.removed);
 }finally{env.restore();}
});

test('peer-key read failures block sending until a successful retry',async()=>{
 const env=fixture(async()=>new Uint8Array());let calls=0,fail=true;
 env.link.command=async(_,op)=>{calls++;assert.equal(op,0x20);if(fail)throw Error('contact unavailable');return new Uint8Array(33);};
 try{const done=showLoRaMessage(env.link,node),dialog=env.body.children[0];await settle();dialog.querySelector('[data-text]').value='hello';await dialog.querySelector('[data-form]').onsubmit(submit);assert.equal(calls,1);assert.ok(dialog.querySelector('[data-send]').disabled);assert.match(dialog.querySelector('[data-status]').textContent,/unavailable/);
 fail=false;await dialog.querySelector('[data-key-read]').onclick();assert.ok(!dialog.querySelector('[data-send]').disabled);assert.match(dialog.querySelector('[data-key]').textContent,/No public key/);dialog.close();await done;
 }finally{env.restore();}
 assert.throws(()=>parsePeerKey(new Uint8Array(32)),/Invalid/);const bad=new Uint8Array(33);bad[5]=1;assert.throws(()=>parsePeerKey(bad),/Invalid/);bad[0]=1;const parsed=parsePeerKey(bad);assert.equal(parsed.known,true);assert.equal(parsed.key[4],1);bad[5]=9;assert.equal(parsed.key[4],1);
});


test('disconnect drains a pending peer-key read before releasing navigation',async()=>{
 const env=fixture(async()=>new Uint8Array());let release,finished=false;
 env.link.command=()=>new Promise(resolve=>release=resolve);
 try{
  const done=showLoRaMessage(env.link,node),dialog=env.body.children[0];done.then(()=>finished=true);
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await turn();
  assert.equal(finished,false);assert.equal(dialog.open,true);assert.equal(dialog.querySelector('[data-send]').disabled,true);
  release(new Uint8Array(33));assert.equal(await done,false);assert.equal(dialog.removed,true);
 }finally{env.restore();}
});
