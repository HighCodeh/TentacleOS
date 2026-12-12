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
import {showPortArchives} from '../src/port_archive_dialog.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='0';this.checked=false;}
 setAttribute(name,value){this[name]=value;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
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
function page(kind){const count=kind===4?0:1,data=new Uint8Array(26+[96,24,84,84,0][kind]*count),view=new DataView(data.buffer);data.set([1,kind,0,0,0,count]);view.setUint32(14,count,true);const text=(offset,value)=>data.set(new TextEncoder().encode(value),offset);if(kind===0){text(26,'scan_c0a80000_c0a800ff.csv');text(74,'192.168.0.0/24');}if(kind===1){text(26,'192.168.0.2');view.setUint32(46,1,true);}if(kind===2){text(26,'192.168.0.2');view.setUint16(42,53,true);data[44]=1;data[45]=1;text(46,'<script>banner</script>');}return data;}
const settle=async()=>{await turn();await turn();};
test('saved scans navigate network to host to ports with safe banner text',async()=>{
 let kind;const env=fixture(async(_,op,data)=>{if(op===0x74)kind=data[0];if(op===0x75)return page(kind);if(op===0x76)return Uint8Array.of(0);});
 try{const done=showPortArchives(env.link),dialog=env.body.children[0];await settle();
 const open=()=>dialog.querySelector('[data-rows]').children[0].children[2].children[0].onclick();open();await settle();assert.equal(kind,1);assert.equal(dialog.querySelector('[data-location]').textContent,'192.168.0.0/24');open();await settle();assert.equal(kind,2);assert.equal(dialog.querySelector('[data-location]').textContent,'192.168.0.0/24 → 192.168.0.2');
 assert.equal(dialog.querySelector('[data-back]').textContent,'← Hosts');
 const cells=dialog.querySelector('[data-rows]').children[0].children;assert.deepEqual(cells.map(node=>node['data-label']),['Port','Protocol','State','Banner']);assert.equal(cells[2].textContent,'OPEN | FILTERED');assert.equal(cells[3].textContent,'<script>banner</script>');assert.equal(cells[3].innerHTML,undefined);
 dialog.querySelector('[data-back]').onclick();await settle();assert.equal(kind,1);assert.equal(dialog.querySelector('[data-back]').textContent,'← Networks');assert.equal(dialog.querySelector('[data-location]').textContent,'192.168.0.0/24');dialog.querySelector('[data-close]').onclick();await done;assert.equal(env.timers.size,0);
 }finally{env.restore();}
});
test('delete requires confirmation and is issued once before reloading networks',async()=>{
 let kind;const requests=[],env=fixture(async(_,op,data)=>{if(op===0x74){kind=data[0];requests.push(kind);}if(op===0x75)return page(kind);if(op===0x76)return Uint8Array.of(0);});
 try{const done=showPortArchives(env.link),dialog=env.body.children[0];await settle();const remove=dialog.querySelector('[data-rows]').children[0].children[2].children[1];remove.onclick();env.body.children.at(-1).querySelector('[data-cancel]').onclick();await settle();assert.deepEqual(requests,[0]);remove.onclick();env.body.children.at(-1).querySelector('[data-accept]').onclick();await settle();assert.deepEqual(requests,[0,4,0]);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('closing waits for pending browse before releasing its worker',async()=>{
 let release;const calls=[],env=fixture(async(_,op)=>{calls.push(op);if(op===0x74)return new Promise(resolve=>release=resolve);if(op===0x76)return Uint8Array.of(0);});
 try{const done=showPortArchives(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('[data-close]').onclick();await settle();assert.deepEqual(calls,[0x74]);release();await done;assert.deepEqual(calls,[0x74,0x76]);assert.equal(env.timers.size,0);
 }finally{env.restore();}
});

test('disconnect clears polling and a failed close stays retryable',async()=>{
 let kind,fail=true;const env=fixture(async(_,op,data)=>{if(op===0x74)kind=data[0];if(op===0x75){const result=page(kind);result[2]=1;result[5]=0;return result.slice(0,26);}if(op===0x76&&fail)throw new Error('SPI timeout');return Uint8Array.of(0);});
 try{const done=showPortArchives(env.link),dialog=env.body.children[0];await settle();assert.equal(env.timers.size,1);dialog.querySelector('[data-close]').onclick();await settle();assert.equal(dialog.open,true);assert.equal(env.timers.size,0);assert.match(dialog.querySelector('[data-status]').textContent,/SPI timeout/);assert.equal(dialog.querySelector('[data-close]').disabled,false);env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await done;assert.equal(dialog.removed,true);}finally{env.restore();}
});

test('host paging uses native forward cursor and backward boundary',async()=>{
 let request;const requests=[],env=fixture(async(_,op,data)=>{if(op===0x74){request=data.slice();requests.push(request);}if(op===0x75){const kind=request[0],result=page(kind),view=new DataView(result.buffer),input=new DataView(request.buffer);result[4]=1;view.setUint32(10,input.getUint32(2,true),true);view.setUint32(18,request[1]?0:input.getUint32(6,true),true);view.setUint32(22,800,true);return result;}if(op===0x76)return Uint8Array.of(0);});
 try{const done=showPortArchives(env.link),dialog=env.body.children[0];await settle();dialog.querySelector('[data-rows]').children[0].children[2].children[0].onclick();await settle();dialog.querySelector('[data-next]').onclick();await settle();let last=requests.at(-1);assert.equal(last[0],1);assert.equal(last[1],0);assert.equal(new DataView(last.buffer).getUint32(6,true),800);assert.equal(new DataView(last.buffer).getUint32(2,true),1);
 dialog.querySelector('[data-prev]').onclick();await settle();last=requests.at(-1);assert.equal(last[1],1);assert.equal(new DataView(last.buffer).getUint32(6,true),800);assert.equal(new DataView(last.buffer).getUint32(2,true),0);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});

for(const action of ['close','disconnect','refresh'])test(`archive delete decision retired by ${action}`,async()=>{
 let kind;const requests=[],env=fixture(async(_,op,data)=>{if(op===0x74){kind=data[0];requests.push(kind);}if(op===0x75)return page(kind);if(op===0x76)return Uint8Array.of(0);});
 try{
  const done=showPortArchives(env.link),dialog=env.body.children[0];await settle();
  const pending=dialog.querySelector('[data-rows]').children[0].children[2].children[1].onclick();const confirmation=env.body.children[1];
  if(action==='close')dialog.querySelector('[data-close]').onclick();
  if(action==='disconnect'){env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));}
  if(action==='refresh')dialog.querySelector('[data-refresh]').onclick();
  await settle();confirmation.querySelector('[data-accept]').onclick();await pending;await settle();
  assert.equal(requests.includes(4),false);if(dialog.open)dialog.querySelector('[data-close]').onclick();await done;
 }finally{env.restore();}
});
