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
import {showPortScanner} from '../src/port_scanner_dialog.mjs';
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){}};this.value='0';this.checked=false;}
 setAttribute(name,value){this[name]=value;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(){this.children=[];}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(command){
 const old={document:globalThis.document,setTimeout:globalThis.setTimeout,clearTimeout:globalThis.clearTimeout},body=new Element(),timers=new Map();let token=0;
 globalThis.document={body,createElement:tag=>new Element(tag)};globalThis.setTimeout=callback=>{timers.set(++token,callback);return token;};globalThis.clearTimeout=id=>timers.delete(id);
 const link=new EventTarget();link.connected=true;link.command=command;
 return {body,timers,link,restore(){Object.assign(globalThis,old);}};
}
function snapshot(busy=false){const data=new Uint8Array(171),view=new DataView(data.buffer);data.set([1,busy?1:4,busy?17:0]);view.setUint16(5,1,true);view.setUint32(43,1,true);view.setUint32(55,1,true);data.set(new TextEncoder().encode('/sdcard/wifi/port_scans/test.csv'),75);return data;}
function rows(){const data=new Uint8Array(89);data.set([1,0,0,0,1]);data.set(new TextEncoder().encode('1.2.3.4'),5);data[21]=53;data[23]=1;data[24]=1;data.set(new TextEncoder().encode('<script>untrusted</script>'),25);return data;}
const submit=dialog=>dialog.querySelector('[data-setup]').onsubmit({preventDefault(){}});
test('scanner opens without network traffic and closes while start is pending',async()=>{
 let release;const calls=[],env=fixture(async(cat,op)=>{assert.equal(cat,1);calls.push(op);if(op===0x70)return new Promise(resolve=>release=resolve);if(op===0x72)return snapshot();});
 try{const done=showPortScanner(env.link),dialog=env.body.children[0];assert.deepEqual(calls,[]);const starting=submit(dialog);await turn();dialog.querySelector('[data-close]').onclick();await turn();assert.deepEqual(calls,[0x70]);release();await starting;await done;assert.deepEqual(calls,[0x70,0x71,0x72]);assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);}finally{env.restore();}
});
test('stop retains partial UDP results with untrusted banners as text and permits reconfiguration',async()=>{
 let stopped=false;const env=fixture(async(_,op)=>{if(op===0x71)stopped=true;if(op===0x72)return snapshot(!stopped);if(op===0x73)return rows();});
 try{const done=showPortScanner(env.link),dialog=env.body.children[0];await submit(dialog);assert.equal(dialog.querySelector('[data-setup]').hidden,true);assert.equal(env.timers.size,1);
 dialog.querySelector('[data-stop]').onclick();await turn();await turn();assert.equal(dialog.open,true);assert.equal(env.timers.size,0);assert.match(dialog.querySelector('[data-status]').textContent,/Partial results/);
 const cells=dialog.querySelector('[data-results]').children[0].children;assert.deepEqual(cells.map(node=>node['data-label']),['Host / port','Protocol','State','Banner']);assert.equal(cells[2].textContent,'OPEN | FILTERED');assert.equal(cells[3].textContent,'<script>untrusted</script>');assert.equal(cells[3].innerHTML,undefined);
 await dialog.querySelector('[data-edit]').onclick();assert.equal(dialog.querySelector('[data-setup]').hidden,false);assert.equal(dialog.querySelector('[data-setup]').querySelector('fieldset').disabled,false);
 dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
});
test('failed scanner stop remains retryable and disconnect removes timers',async()=>{
 let fail=true;const env=fixture(async(_,op)=>{if(op===0x71&&fail)throw new Error('SPI timeout');if(op===0x72)return snapshot(true);if(op===0x73)return rows();});
 try{const done=showPortScanner(env.link),dialog=env.body.children[0];await submit(dialog);dialog.querySelector('[data-close]').onclick();await turn();assert.equal(dialog.open,true);assert.equal(dialog.querySelector('[data-close]').disabled,false);assert.match(dialog.querySelector('[data-status]').textContent,/SPI timeout/);assert.equal(env.timers.size,0);
 env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await done;assert.equal(dialog.removed,true);assert.equal(env.timers.size,0);}finally{env.restore();}
});
test('new scan clears previous results before start and first status resolve',async()=>{
 let starts=0,releaseStart,releaseStatus;
 const env=fixture(async(_,op)=>{
  if(op===0x70&&++starts===2)return new Promise(resolve=>releaseStart=resolve);
  if(op===0x72&&starts===2)return new Promise(resolve=>releaseStatus=resolve);
  if(op===0x72)return snapshot();if(op===0x73)return rows();
 });
 try{
  const done=showPortScanner(env.link),dialog=env.body.children[0],$=selector=>dialog.querySelector(selector);
  await submit(dialog);assert.equal($('[data-results]').children.length,1);
  await $('[data-edit]').onclick();const pending=submit(dialog);await turn();
  assert.equal($('[data-phase]').textContent,'Starting scan…');assert.equal($('[data-progress]').value,0);
  assert.equal($('[data-results]').children.length,0);assert.equal($('[data-storage]').textContent,'');
  assert.equal($('[data-edit]').disabled,true);assert.equal($('[data-prev]').disabled,true);
  releaseStart();await turn();assert.equal($('[data-live]').hidden,false);
  assert.equal($('[data-phase]').textContent,'Starting scan…');assert.equal($('[data-results]').children.length,0);
  releaseStatus(snapshot(true));await pending;assert.match($('[data-phase]').textContent,/Scanning/);
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));await done;
 }finally{env.restore();}
});
test('failed scan without uplink shows guidance and allows configure and close',async()=>{
 const failed=new Uint8Array(171);failed.set([1,5,0]);new DataView(failed.buffer).setInt32(7,0x103,true);
 const env=fixture(async(_,op)=>{if(op===0x72)return failed;if(op===0x73)return new Uint8Array(5);});
 try{
  const done=showPortScanner(env.link),dialog=env.body.children[0];await submit(dialog);
  assert.match(dialog.querySelector('[data-status]').textContent,/Wi-Fi uplink/);
  assert.match(dialog.querySelector('[data-status]').textContent,/No results were collected/);
  assert.equal(dialog.querySelector('[data-stop]').disabled,true);
  assert.equal(dialog.querySelector('[data-edit]').disabled,false);
  assert.equal(dialog.querySelector('[data-results]').children[0].children[0].textContent,'No port results collected.');
  assert.equal(env.timers.size,0);
  await dialog.querySelector('[data-edit]').onclick();assert.equal(dialog.querySelector('[data-setup]').hidden,false);
  dialog.querySelector('[data-close]').onclick();await done;assert.equal(dialog.removed,true);
 }finally{env.restore();}
});

test('ping failure retains discovery progress and port phase uses all-host accounting',async()=>{
 for(const discovered of [false,true]){
  const data=new Uint8Array(171);data.set([1,5,4|(discovered?8:0)]);const view=new DataView(data.buffer);view.setInt32(7,0x107,true);
  [32,31,254,31,1,0,104,0,0,0,0].forEach((value,index)=>view.setUint32(15+index*4,value,true));
  const env=fixture(async(_,op)=>{if(op===0x72)return data;if(op===0x73)return new Uint8Array(5);});
  try{const done=showPortScanner(env.link),dialog=env.body.children[0];await submit(dialog);
   assert.match(dialog.querySelector('[data-counts]').textContent,discovered?/31\/254 hosts/:/32\/254 hosts probed/);
   assert.ok(dialog.querySelector('[data-progress]').value<13);
   assert.equal(dialog.querySelector('[data-results]').children[0].children[0].textContent,'No port results collected.');
   dialog.querySelector('[data-close]').onclick();await done;
  }finally{env.restore();}
 }
});
