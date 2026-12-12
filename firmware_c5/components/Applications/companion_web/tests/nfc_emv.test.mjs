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
import {EmvSession,parseEmvStatus,parseEmvCard} from '../src/nfc_emv.mjs';
const ack=()=>Uint8Array.of(7,0,0,0);
function status(active=false){const bytes=new Uint8Array(32);bytes[0]=7;bytes[4]=Number(active);return bytes;}
function card(){const bytes=new Uint8Array(1148);bytes[0]=7;bytes[5]=1;bytes[6]=16;bytes[7]=16;bytes[34]=0xa0;let offset=84;for(let i=0;i<14;i++){bytes[offset++]=27;bytes.fill(0x55,offset,offset+27);offset+=27;}for(let i=0;i<16*6;i++){bytes[offset++]=6;bytes.fill(0x99,offset,offset+6);offset+=6;}return bytes;}
test('EMV application decoder handles maximum fields/logs without aliasing input',()=>{
 const bytes=card(),padded=new Uint8Array(1160);padded.set(bytes,5);const result=parseEmvCard(padded.subarray(5,1153),7,0);assert.equal(result.fields.length,14);assert.equal(result.fields[13].length,27);assert.equal(result.logs.length,16);assert.equal(result.logs[15][5][5],0x99);padded.fill(0);assert.equal(result.aid[0],0xa0);
});
test('EMV decoder rejects malformed sizes, tickets, lengths, trailing data and text',()=>{
 const bytes=card();for(const [offset,value] of [[0,8],[4,1],[5,2],[6,17],[7,17],[84,28],[476,7]]){const bad=bytes.slice();bad[offset]=value;assert.throws(()=>parseEmvCard(bad,7,0));}
 for(const length of [0,83,84,1147])assert.throws(()=>parseEmvCard(bytes.subarray(0,length),7,0));
 const text=bytes.slice();text.fill(65,17,34);assert.throws(()=>parseEmvCard(text,7,0));
 const extra=new Uint8Array(99);extra[0]=7;assert.throws(()=>parseEmvCard(extra,7,0));
});
test('EMV status bounds and signed errors are validated',()=>{
 const bytes=status();bytes[15]=4;bytes[16]=0xab;new DataView(bytes.buffer).setInt32(8,-1,true);assert.equal(parseEmvStatus(bytes,7).error,-1);
 for(const [offset,value] of [[0,8],[4,2],[5,2],[6,7],[7,7],[14,9],[15,11],[26,1]]){const bad=bytes.slice();bad[offset]=value;assert.throws(()=>parseEmvStatus(bad,7));}
});
test('EMV filename validation happens before radio access',async()=>{
 const session=new EmvSession({command(){throw Error('Unexpected command');}});
 for(const name of ['', '../x', 'x/y', 'x\\y', 'x\n', 'é'.repeat(55)])await assert.rejects(session.start(name));assert.equal(session.used,false);
});
test('EMV closing during start drains the acknowledgement before stop',async()=>{
 let resolve;const calls=[];const link={connected:true,async command(cat,op,payload){calls.push([op,[...payload]]);if(op===0x38)return await new Promise(done=>resolve=done);return status();}};
 const session=new EmvSession(link),pending=session.start();await Promise.resolve();const closing=session.stop();resolve(ack());await pending;await closing;assert.deepEqual(calls,[[0x38,[]],[0x3a,[7,0,0,0]]]);await assert.rejects(session.card(0));
});
test('EMV lost start reply uses empty stop and allows retry after transport error',async()=>{
 let stops=0;const session=new EmvSession({connected:true,async command(cat,op,payload){if(op===0x38)throw Error('Lost response');assert.equal(payload.length,0);if(++stops===1)throw Error('busy');return status();}});
 await assert.rejects(session.start());await assert.rejects(session.stop());assert.equal(session.used,true);await session.stop();assert.equal(session.used,false);
});

class Element{
 constructor(tag){this.tag=tag;this.children=[];this.listeners={};this.nodes=new Map();this.classList={add(){},remove(){},toggle(){}};this.value='';this.checked=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 get childElementCount(){return this.children.length;}
 querySelectorAll(){return ['[data-up]','[data-prev]','[data-next]','[data-retry]'].map(selector=>this.querySelector(selector));}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 setAttribute(name,value){this[name]=value;}
 addEventListener(name,callback){this.listeners[name]=callback;}
 focus(){this.focused=true;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.removed=true;}
}

const turn=()=>new Promise(resolve=>setImmediate(resolve));



import {showNfcEmv} from '../src/nfc_emv_dialog.mjs';
test('EMV dialog drains in-flight start before closing and clears rendered metadata',async()=>{
 const old=globalThis.document;let dialog,resolve;const calls=[];
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};
 const link={connected:true,addEventListener(){},removeEventListener(){},async command(cat,op,payload){calls.push([op,[...payload]]);if(op===0x38)return await new Promise(done=>resolve=done);return status();}};
 try{const done=showNfcEmv(link);const started=dialog.querySelector('[data-scan]').onclick();await turn();const closed=dialog.querySelector('[data-close]').onclick();assert.equal(dialog.removed,undefined);resolve(ack());await started;await closed;await done;assert.deepEqual(calls,[[0x38,[]],[0x3a,[7,0,0,0]]]);assert.equal(dialog.removed,true);assert.equal(dialog.querySelector('[data-fields]').children.length,0);}finally{globalThis.document=old;}
});
test('EMV dialog renders completed application and log fields as text',async()=>{
 const oldDocument=globalThis.document,oldTimeout=globalThis.setTimeout,oldClear=globalThis.clearTimeout;let dialog,poll;
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};globalThis.setTimeout=callback=>{poll=callback;return 1;};globalThis.clearTimeout=()=>{};
 const link={connected:true,addEventListener(){},removeEventListener(){},async command(cat,op){if(op===0x38)return ack();if(op===0x3b)return card();const value=status();value[6]=6;value[14]=1;return value;}};
 try{const done=showNfcEmv(link);await dialog.querySelector('[data-scan]').onclick();await poll();assert.equal(dialog.querySelector('[data-fields]').children.length,17);assert.equal(dialog.querySelector('[data-logs]').children.length,16);assert.equal(dialog.querySelector('[data-app]').disabled,false);assert.match(dialog.querySelector('[data-summary]').textContent,/Read complete/);await dialog.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=oldDocument;globalThis.setTimeout=oldTimeout;globalThis.clearTimeout=oldClear;}
});

test('EMV saved profile uses shared picker and sends only the selected basename',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const starts=[];
 link.command=async(cat,op,payload)=>{if(op===0x40){const name=new TextEncoder().encode('emv_saved.nfc');return Uint8Array.of(0,1,0,0,10,0,0,0,name.length,...name);}if(op===0x38){starts.push(new TextDecoder().decode(payload));return ack();}return status();};
 try{const done=showNfcEmv(link),dialog=body.children[0];const load=dialog.querySelector('[data-load]').onclick();await turn();assert.equal(body.children[1].querySelector('.picker-path').textContent,'/sdcard/nfc/dumps');body.children[1].querySelector('.picker-items').children[0].onclick();await load;assert.deepEqual(starts,['emv_saved.nfc']);await dialog.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=old;}
});
test('Cancelling EMV file selection never starts a scan',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let starts=0;link.command=async(cat,op)=>{if(op===0x40)return Uint8Array.of(0,0,0);starts++;throw Error('Unexpected acquisition');};
 try{const done=showNfcEmv(link),dialog=body.children[0];const load=dialog.querySelector('[data-load]').onclick();await turn();body.children[1].querySelector('header button').onclick();await load;assert.equal(starts,0);assert.equal(dialog.querySelector('[data-scan]').disabled,false);await dialog.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=old;}
});

test('EMV partial metadata is readable only after confirmed RF cleanup',async()=>{
 let stopped=false;const calls=[];
 const link={connected:true,async command(cat,op){calls.push(op);if(op===0x38)return ack();if(op===0x3b)return card();const value=status(!stopped);value[5]=1;value[14]=2;return value;}};
 const session=new EmvSession(link);await session.start();await session.stop();await assert.rejects(session.card(0));
 stopped=true;await session.stop();assert.equal((await session.card(0)).fields.length,14);await assert.rejects(session.card(2));await assert.rejects(session.start());assert.equal(calls.filter(op=>op===0x38).length,1);
});
test('EMV Stop retains partial results and application navigation without restarting RF',async()=>{
 const oldDocument=globalThis.document,oldTimeout=globalThis.setTimeout,oldClear=globalThis.clearTimeout;let dialog,poll;const calls=[];
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};globalThis.setTimeout=callback=>{poll=callback;return 1;};globalThis.clearTimeout=()=>{};
 const link={connected:true,addEventListener(){},removeEventListener(){},async command(cat,op,payload){calls.push(op);if(op===0x38)return ack();if(op===0x3b){const value=card();value[4]=payload[4];value[5]=0;return value;}const value=status(op===0x39);value[5]=Number(op===0x3a);value[14]=2;return value;}};
 try{const done=showNfcEmv(link);await dialog.querySelector('[data-scan]').onclick();await poll();await dialog.querySelector('[data-stop]').onclick();assert.equal(dialog.querySelector('[data-fields]').children.length,17);assert.match(dialog.querySelector('[data-summary]').textContent,/Partial/);assert.equal(dialog.querySelector('[data-app]').disabled,false);dialog.querySelector('[data-app]').value='1';await dialog.querySelector('[data-app]').onchange();assert.equal(calls.filter(op=>op===0x3b).length,2);assert.equal(calls.filter(op=>op===0x38).length,1);await dialog.querySelector('[data-close]').onclick();await done;}finally{globalThis.document=oldDocument;globalThis.setTimeout=oldTimeout;globalThis.clearTimeout=oldClear;}
});

test('EMV retires a pending start permanently across reconnection',async()=>{
 let resolve;const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;return await new Promise(done=>resolve=done);};
 const session=new EmvSession(link),pending=session.start();await Promise.resolve();
 link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
 resolve(ack());await assert.rejects(pending,/connection ended/);assert.equal(session.ticket,0);
 assert.equal(await session.stop(),null);assert.equal(calls,1);session.dispose();
});
test('EMV rejects queued work and late replies after connection replacement',async()=>{
 let resolve;const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;if(calls===1)return ack();return await new Promise(done=>resolve=done);};
 const session=new EmvSession(link);await session.start();
 const pending=session.status(),queued=session.status();
 const rejected=Promise.all([assert.rejects(pending,/connection ended/),assert.rejects(queued,/connection ended/)]);
 await Promise.resolve();link.dispatchEvent(new Event('disconnected'));resolve(status());await rejected;
 assert.equal(calls,2);assert.equal(await session.stop(),null);session.dispose();
});
