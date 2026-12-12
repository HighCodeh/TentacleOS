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
import {showMouse,showKeyboard} from '../src/mouse_dialog.mjs';
class Element {
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};}
 setAttribute(name,value){this[name]=value;}
 append(...items){this.children.push(...items);}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command) {
 const old={document:globalThis.document,window:globalThis.window,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout};
 const body=new Element(),timers=new Map();let token=0;
 globalThis.document=Object.assign(new EventTarget(),{body,createElement:tag=>new Element(tag)});
 globalThis.window=new EventTarget();
 globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};
 globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=command;
 return {body,link,timers,async tick(){const [id,callback]=timers.entries().next().value;timers.delete(id);callback();await turn();},restore(){Object.assign(globalThis,old);}};
}

test('mouse panel closes safely while initialization is pending',async()=>{
 let accept,stopped=false;const calls=[];
 const env=fixture(async(cat,op)=>{calls.push(op);if(op===0x14)await new Promise(resolve=>accept=resolve);if(op===0x16)return Uint8Array.of(stopped?0:1);if(op===0x11)stopped=true;});
 try{
  const result=showMouse(env.link,0),dialog=env.body.children[0];await turn();
  dialog.querySelector('.mouse-close').onclick();await turn();assert.deepEqual(calls,[0x14]);
  accept();await result;assert.equal(stopped,true);assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
test('mouse panel stops on lost focus and offers retry when stopping fails',async()=>{
 let stopped=false,fail=true;
 const env=fixture(async(cat,op)=>{if(op===0x16)return Uint8Array.of(stopped?0:2);if(op===0x11){if(fail)throw new Error('USB teardown timeout');stopped=true;}});
 try{
  const result=showMouse(env.link,0),dialog=env.body.children[0];await turn();
  globalThis.window.dispatchEvent(new Event('blur'));await turn();
  assert.equal(dialog.open,true);assert.equal(dialog.querySelector('.mouse-close').disabled,false);
  assert.equal(dialog.querySelector('[role="status"]').textContent,'USB teardown timeout');
  fail=false;dialog.querySelector('.mouse-close').onclick();await result;assert.equal(stopped,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
test('mouse panel retires polling when transport disconnects',async()=>{
 const env=fixture(async(cat,op)=>op===0x16?Uint8Array.of(2):undefined);
 try{
  const result=showMouse(env.link,1),dialog=env.body.children[0];await turn();
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await result;
  assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});

test('jiggle is explicit and stops on blur without another queued movement',async()=>{
 let stopped=false;const reports=[];
 const env=fixture(async(cat,op,data)=>{if(op===0x16)return Uint8Array.of(stopped?0:2);if(op===0x11)stopped=true;if(op===0x15)reports.push(data);});
 try{const result=showMouse(env.link,0),dialog=env.body.children[0];await turn();assert.equal(reports.length,0);const toggle=dialog.querySelector('.mouse-jiggle');toggle.onclick();await turn();assert.equal(reports.length,1);assert.equal(toggle['aria-pressed'],'true');globalThis.window.dispatchEvent(new Event('blur'));await result;assert.equal(stopped,true);assert.equal(env.timers.size,0);assert.equal(reports.length,1);}finally{env.restore();}
});

test('Bluetooth keyboard uses modifiers and key reports without mouse motion',async()=>{
 let stopped=false;const reports=[];const env=fixture(async(cat,op,data)=>{reports.push([op,data]);if(op===0x16)return Uint8Array.of(stopped?0:2);if(op===0x11)stopped=true;});
 try{const done=showKeyboard(env.link),dialog=env.body.children[0];await turn();assert.deepEqual([...reports[0][1]],[1]);assert.equal(dialog.querySelector('.mouse-jiggle').hidden,true);
 const all=node=>[node,...node.children.flatMap(all)];const nodes=all(dialog.querySelector('.mouse-controls'));
 nodes.find(n=>n.textContent==='GUI / Command').onclick();nodes.find(n=>n.textContent==='Alt / Option').onclick();nodes.find(n=>n.textContent==='A').onclick();await turn();
 const key=reports.find(r=>r[0]===0x17);assert.deepEqual([...key[1]],[4,12]);assert.equal(reports.some(r=>r[0]===0x15),false);
 dialog.querySelector('.mouse-close').onclick();await done;assert.equal(stopped,true);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});


test('keyboard modifiers wait for HID readiness and disable after a report error',async()=>{
 let state=1,stopped=false;const env=fixture(async(cat,op)=>{if(op===0x16)return Uint8Array.of(stopped?0:state);if(op===0x11)stopped=true;if(op===0x17)throw new Error('HID unavailable');});
 try{
  const done=showKeyboard(env.link),dialog=env.body.children[0];await turn();
  const all=node=>[node,...node.children.flatMap(all)];const nodes=all(dialog.querySelector('.mouse-controls'));
  const ctrl=nodes.find(n=>n.textContent==='Ctrl'),key=nodes.find(n=>n.textContent==='A');
  assert.equal(ctrl.disabled,true);ctrl.onclick();assert.equal(ctrl['aria-pressed'],'false');
  state=2;await env.tick();assert.equal(ctrl.disabled,false);ctrl.onclick();assert.equal(ctrl['aria-pressed'],'true');
  key.onclick();await turn();assert.equal(ctrl.disabled,true);assert.equal(key.disabled,true);
  assert.equal(dialog.querySelector('[role="status"]').textContent,'HID unavailable');
  dialog.querySelector('.mouse-close').onclick();await done;
 }finally{env.restore();}
});
