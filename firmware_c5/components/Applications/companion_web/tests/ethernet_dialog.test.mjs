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
import {showEthernetSharing} from '../src/ethernet_dialog.mjs';
class Element extends EventTarget {
  nodes=new Map(); children=[]; classList={add(){},toggle(){}};
  querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
  append(node){this.children.push(node);}
  showModal(){this.open=true;}
  remove(){this.removed=true;}
}
const settle=async()=>{await new Promise(setImmediate);await new Promise(setImmediate);};
function fixture(command){
  const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout};
  const body=new Element(),timers=new Map();let next=0;
  globalThis.document={body,createElement:()=>new Element()};
  globalThis.setTimeout=callback=>{timers.set(++next,callback);return next;};
  globalThis.clearTimeout=id=>timers.delete(id);
  const link=new EventTarget();link.connected=true;link.command=command;
  link.close=async()=>{link.connected=false;link.dispatchEvent(new Event('disconnected'));};
  return {body,timers,link,async step(){const first=timers.entries().next().value;assert.ok(first);timers.delete(first[0]);first[1]();await settle();},restore(){Object.assign(globalThis,old);}};
}
function status(running=true,error=0){
  const data=new Uint8Array(185),view=new DataView(data.buffer);
  data.set([1,Number(running),error?7:5,11]);view.setUint32(4,7,true);view.setInt32(8,error,true);
  data.set([192,168,1,5],12);view.setUint32(16,2048,true);
  data.set(new TextEncoder().encode('<unsafe hotspot>'),24);return data;
}
test('Close during pending start waits for the ticket, sends stop once, then waits for cleanup',async()=>{
  let resolveStart,polls=0;const calls=[];
  const env=fixture(async(_,op)=>{calls.push(op);if(op===0x80)return new Promise(resolve=>resolveStart=resolve);return op===0x81?status(++polls<2):new Uint8Array();});
  try{
    const done=showEthernetSharing(env.link),dialog=env.body.children[0];
    dialog.querySelector('[data-start]').onclick();await settle();
    dialog.querySelector('[data-close]').onclick();assert.ok(!dialog.removed);
    resolveStart(Uint8Array.of(7,0,0,0));await settle();await env.step();
    assert.deepEqual(calls,[0x80,0x82,0x81]);assert.ok(!dialog.removed);
    await env.step();await done;
    assert.deepEqual(calls,[0x80,0x82,0x81,0x81]);assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);
  }finally{env.restore();}
});
test('Status renders bytes and untrusted hotspot text; error remains stoppable',async()=>{
  const calls=[];const env=fixture(async(_,op)=>{calls.push(op);return op===0x80?Uint8Array.of(7,0,0,0):status(true,0x103);});
  try{
    const done=showEthernetSharing(env.link),dialog=env.body.children[0];
    dialog.querySelector('[data-start]').onclick();await settle();await env.step();
    assert.equal(dialog.querySelector('[data-ssid]').textContent,'<unsafe hotspot>');
    assert.match(dialog.querySelector('[data-rx]').textContent,/bytes$/);
    assert.match(dialog.querySelector('[data-status]').textContent,/0x00000103/);
    assert.equal(dialog.querySelector('[data-stop]').disabled,false);
    dialog.querySelector('[data-stop]').onclick();await settle();assert.equal(calls.at(-1),0x82);
    await env.link.close();await done;assert.equal(env.timers.size,0);
  }finally{env.restore();}
});
test('Disconnect during polling retires the dialog and ignores late replies',async()=>{
  let resolveStatus;const calls=[];
  const env=fixture(async(_,op)=>{calls.push(op);return op===0x80?Uint8Array.of(7,0,0,0):new Promise(resolve=>resolveStatus=resolve);});
  try{
    const done=showEthernetSharing(env.link),dialog=env.body.children[0];
    dialog.querySelector('[data-start]').onclick();await settle();await env.step();
    await env.link.close();await done;env.link.connected=true;
    resolveStatus(status());await settle();
    assert.deepEqual(calls,[0x80,0x81]);assert.equal(env.timers.size,0);
    assert.equal(dialog.querySelector('[data-ip]').textContent,undefined);
  }finally{env.restore();}
});
test('Escape before starting closes without touching hardware',async()=>{
  const env=fixture(async()=>{throw new Error('Unexpected command');});
  try{const done=showEthernetSharing(env.link),dialog=env.body.children[0];
    const event=new Event('cancel',{cancelable:true});dialog.dispatchEvent(event);
    await done;assert.equal(event.defaultPrevented,true);assert.equal(dialog.removed,true);
  }finally{env.restore();}
});
