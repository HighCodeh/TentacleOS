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
import {parseNfcProtocol,parseNfcPage,NfcProtocolSession,nfcReadTypes} from '../src/nfc_protocol.mjs';
import {showNfcProtocol} from '../src/nfc_protocol_dialog.mjs';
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

function reply({ticket=7,state=1,operation=0,lines=[]}={}){
 const data=new Uint8Array(492),view=new DataView(data.buffer);view.setUint32(0,ticket,true);
 data[4]=state===1?1:0;data[5]=state;data[6]=operation;data[7]=lines.length;
 data.set(new TextEncoder().encode('Tag details'),12);
 lines.forEach((line,index)=>data.set(new TextEncoder().encode(line),44+index*64));return data;
}
const ack=()=>Uint8Array.of(7,0,0,0);
test('NFC protocol decodes bounded result text, sliced buffers and signed errors',()=>{
 const data=reply({state:2,lines:['UID: 1234','<script>']});new DataView(data.buffer).setInt32(8,-1,true);
 const padded=new Uint8Array(500);padded.set(data,4);const result=parseNfcProtocol(padded.subarray(4,496),7,0);
 assert.equal(result.running,false);assert.equal(result.error,-1);assert.deepEqual(result.lines,['UID: 1234','<script>']);
 for(const [offset,value] of [[4,2],[5,5],[6,10],[7,8],[0,8]]){const invalid=data.slice();invalid[offset]=value;assert.throws(()=>parseNfcProtocol(invalid,7,0));}
 const invalid=data.slice();invalid.fill(65,12,44);assert.throws(()=>parseNfcProtocol(invalid));
 assert.throws(()=>parseNfcProtocol(data.slice(0,-1)));
});
test('NFC close drains start, uses its ticket, and waits for actual stop completion',async()=>{
 let release;const calls=[];let stopping=true;
 const link={connected:true,command:async(cat,op,data)=>{assert.equal(cat,0x12);calls.push([op,[...data]]);if(op===0x20)return new Promise(resolve=>release=resolve);return reply({state:stopping?1:4});}};
 const session=new NfcProtocolSession(link),start=session.start(0);await turn();
 const stop=session.stop();await turn();assert.equal(calls.length,1);release(ack());await start;
 assert.equal((await stop).running,true);assert.equal(session.used,true);
 stopping=false;assert.equal((await session.stop()).running,false);assert.equal(session.used,false);
 assert.deepEqual(calls,[[0x20,[0]],[0x22,[7,0,0,0]],[0x22,[7,0,0,0]]]);
 await assert.rejects(session.start(0),/state/);
});
test('lost NFC start reply recovers with session stop and failed stop is retryable',async()=>{
 const calls=[];let stops=0;
 const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
  calls.push([op,data.length]);if(op===0x20)throw Error('timeout');if(++stops===1)throw Error('busy');return reply({state:0,ticket:0});
 }});
 await assert.rejects(session.start(0),/timeout/);await assert.rejects(session.stop(),/busy/);
 assert.equal(session.used,true);await session.stop();assert.equal(session.used,false);
 assert.deepEqual(calls,[[0x20,1],[0x22,0],[0x22,0]]);
});
test('completed NFC status permits another dialog run without a stop command',async()=>{
 const session=new NfcProtocolSession({connected:true,command:async(_,op)=>op===0x20?ack():reply({state:2})});
 await session.start(0);assert.equal((await session.status()).state,2);assert.equal(session.used,false);assert.equal(await session.stop(),null);
});
test('NFC dialog disconnect drains start without rendering late results or sending stop offline',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 let resolve,calls=0;const link=new EventTarget();link.connected=true;link.command=async()=>{calls++;return new Promise(yes=>resolve=yes);};
 try{
  let finished=false;const done=showNfcProtocol(link);done.then(()=>finished=true);
  const dialog=body.children[0],query=s=>dialog.querySelector(s);query('[data-type]').value='0';
  const start=query('[data-start]').onclick();await turn();link.connected=false;link.dispatchEvent(new Event('disconnected'));
  await turn();assert.equal(finished,false);assert.equal(query('[data-start]').disabled,true);
  resolve(ack());await start;await done;assert.equal(calls,1);assert.ok(dialog.removed);assert.equal(query('[data-lines]').children.length,0);
 }finally{globalThis.document=previous;}
});
test('NFC dialog is passive and close before starting sends no radio commands',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;link.command=async()=>{throw Error('Unexpected radio operation');};
 try{const done=showNfcProtocol(link),dialog=body.children[0];await dialog.querySelector('[data-close]').onclick();await done;assert.ok(dialog.removed);}
 finally{globalThis.document=previous;}
});

test('NFC dialog close during start drains it and keeps cleanup retryable after a stop error',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 let resolve,stops=0;const calls=[],link=new EventTarget();link.connected=true;
 link.command=async(_,op)=>{calls.push(op);if(op===0x20)return new Promise(yes=>resolve=yes);if(++stops===1)throw Error('cleanup busy');return reply({state:4});};
 try{
  let finished=false;const done=showNfcProtocol(link);done.then(()=>finished=true);
  const dialog=body.children[0],query=s=>dialog.querySelector(s);query('[data-type]').value='0';
  const start=query('[data-start]').onclick();await turn();
  const close=query('[data-close]').onclick();await turn();assert.deepEqual(calls,[0x20]);
  resolve(ack());await start;await close;
  assert.equal(finished,false);assert.equal(query('[data-close]').disabled,false);assert.match(query('[data-status]').textContent,/cleanup busy/);
  await query('[data-close]').onclick();await done;assert.ok(dialog.removed);
  assert.deepEqual(calls,[0x20,0x22,0x22]);
 }finally{globalThis.document=previous;}
});

test('every NFC reader preserves its selector through start and status',async()=>{
 assert.deepEqual(nfcReadTypes,['Ultralight / NTAG','NDEF','ISO15693 / NFC-V','FeliCa','DESFire','ST25TB','SLIX','NTAG4xx','Texkom','MIFARE Plus','MIFARE Classic · full capture']);
 for(let operation=0;operation<nfcReadTypes.length;operation++){
  const selector=operation===10?42:operation;
  const session=new NfcProtocolSession({connected:true,command:async(cat,op,data)=>{
   assert.equal(cat,0x12);if(op===0x20){assert.deepEqual([...data],[selector]);return ack();}
   assert.equal(op,0x21);return reply({operation:selector,state:2});
  }});
  await session.start(operation);assert.equal((await session.status()).operation,selector);
 }
 const session=new NfcProtocolSession({connected:true,command(){assert.fail('invalid selector sent');}});
 await assert.rejects(session.start(nfcReadTypes.length));
});

test('NFC detail pages validate capture, bounds and terminated literal text',async()=>{
 const data=new Uint8Array(14),view=new DataView(data.buffer);view.setUint32(0,7,true);view.setUint16(4,1,true);view.setUint16(6,3,true);data.set(new TextEncoder().encode('<tag>'),8);
 assert.deepEqual(parseNfcPage(data,7,1),{page:1,count:3,text:'<tag>'});
 assert.throws(()=>parseNfcPage(data,8,1));assert.throws(()=>parseNfcPage(data,7,0));
 for(const [offset,value] of [[6,0],[6,1],[13,1],[9,0]]){const bad=data.slice();bad[offset]=value;assert.throws(()=>parseNfcPage(bad,7,1));}
 let release;const calls=[];
 const session=new NfcProtocolSession({connected:true,command:async(_,op,payload)=>{
  calls.push(op);if(op===0x20)return ack();if(op===0x21)return reply({state:2});
  assert.deepEqual([...payload],[7,0,0,0,1,0]);return new Promise(resolve=>release=resolve);
 }});
 await session.start(0);await assert.rejects(session.page(1));await session.status();
 const page=session.page(1);await turn();let stopped=false;const stop=session.stop().then(()=>stopped=true);
 await turn();assert.equal(stopped,false);release(data);assert.equal((await page).text,'<tag>');await stop;
 assert.deepEqual(calls,[0x20,0x21,0x23]);
});

test('scoped NFC keys are encoded only for supported readers and wiped after transport settles',async()=>{
 for(const operation of [0,3,9]){
  for(const fails of [false,true]){
   let retained,copy;
   const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
    assert.equal(op,0x20);retained=data;copy=data.slice();if(fails)throw Error('lost response');return ack();
   }});
   const pending=session.start(operation,{key:'0123456789abcdef0123456789abcdef',secure:operation===0});
   if(fails)await assert.rejects(pending,/lost response/);else await pending;
   assert.deepEqual([...copy.slice(0,4)],[operation,operation===0?3:1,1,35]);
   assert.ok(retained.every(value=>value===0));
  }
 }
 let calls=0;
 for(const [operation,key,secure] of [[4,'00'.repeat(16),false],[3,'00'.repeat(16),true],[0,'invalid',false]]){
  const session=new NfcProtocolSession({command:async()=>{calls++;return ack();}});
  await assert.rejects(session.start(operation,{key,secure}),/key/);assert.equal(session.used,false);
 }
 assert.equal(calls,0);
});

test('NFC key controls follow reader type and clear submitted secrets before acknowledgement',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let release,packet;
 link.command=async(_,op,data)=>{if(op===0x20){packet=data.slice();return new Promise(resolve=>release=resolve);}return reply({state:4});};
 try{
  const done=showNfcProtocol(link),dialog=body.children[0],query=s=>dialog.querySelector(s);
  query('[data-type]').value='3';query('[data-key]').value='secret';query('[data-type]').onchange();
  assert.equal(query('[data-key]').value,'');assert.equal(query('[data-auth]').hidden,false);assert.equal(query('[data-secure-label]').hidden,true);
  query('[data-type]').value='4';query('[data-type]').onchange();assert.equal(query('[data-auth]').hidden,true);
  query('[data-type]').value='0';query('[data-type]').onchange();
  query('[data-key]').value='ab'.repeat(16);query('[data-secure]').checked=true;
  const start=query('[data-start]').onclick();assert.equal(query('[data-key]').value,'');assert.equal(query('[data-secure]').checked,false);
  await turn();assert.equal(packet[1],3);assert.equal(packet[2],0xab);
  query('[data-key]').value='temporary';link.connected=false;link.dispatchEvent(new Event('disconnected'));
  assert.equal(query('[data-key]').value,'');release(ack());await start;await done;
 }finally{globalThis.document=previous;}
});


test('NFC secure read without a key does not silently start an unauthenticated read',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let calls=0;link.command=async()=>{calls++;return ack();};
 try{
  const done=showNfcProtocol(link),dialog=body.children[0],query=s=>dialog.querySelector(s);
  query('[data-type]').value='0';query('[data-secure]').checked=true;
  await query('[data-start]').onclick();assert.equal(calls,0);
  assert.match(query('[data-status]').textContent,/Enter a key/);assert.equal(query('[data-key]').focused,true);
  await query('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;}
});

test('saved profile selectors preserve UTF-8 filename and accept load status',async()=>{
 for(let kind=0;kind<5;kind++){
  const calls=[];const session=new NfcProtocolSession({connected:true,command:async(c,o,p)=>{calls.push([c,o,p.slice()]);return o===0x20?ack():reply({operation:10+kind,state:2});}});
  await session.load(kind,'cartão.nfc');assert.equal(calls[0][2][0],10+kind);assert.equal(new TextDecoder().decode(calls[0][2].slice(1)),'cartão.nfc');
  const result=await session.status();assert.equal(result.operation,10+kind);assert.equal(session.used,false);
 }
});
test('saved profile rejects unsafe names before sending and drains close during load',async()=>{
 let release;const calls=[];const session=new NfcProtocolSession({connected:true,command:async(c,o,p)=>{calls.push(o);if(o===0x20)return new Promise(resolve=>release=resolve);assert.deepEqual([...p],[7,0,0,0]);return reply({operation:10,state:4});}});
 for(const name of ['', '../x.nfc','x/y.nfc','x\\y.nfc','x\0.nfc','x\n.nfc','é'.repeat(60)])await assert.rejects(session.load(0,name));assert.equal(calls.length,0);
 const loading=session.load(0,'tag.nfc');await turn();const closing=session.stop();await turn();assert.deepEqual(calls,[0x20]);release(ack());await loading;await closing;assert.deepEqual(calls,[0x20,0x22]);
});
test('saved profile dialog requires selection and never starts a physical reader',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let calls=0;link.command=async()=>{calls++;throw Error('Unexpected command');};
 try{const done=showNfcProtocol(link,true),dialog=body.children[0],query=s=>dialog.querySelector(s);assert.equal(query('[data-start]').disabled,true);assert.equal(query('[data-auth]').hidden,true);assert.equal(query('[data-file]').hidden,false);await query('[data-start]').onclick();assert.equal(calls,0);await query('[data-close]').onclick();await done;}finally{globalThis.document=old;}
});

test('loaded profiles emulate with a new ticket and close drains admission',async()=>{
 for(let kind=0;kind<5;kind++){
  let release;const calls=[];
  const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
   calls.push([op,[...data]]);
   if(op===0x20)return ack();
   if(op===0x21)return reply({operation:10+kind,state:2});
   if(op===0x24)return new Promise(resolve=>release=resolve);
   return reply({ticket:8,operation:15+kind,state:4});
  }});
  await assert.rejects(session.emulate());await session.load(kind,'tag.nfc');
  await assert.rejects(session.emulate());await session.status();
  const pending=session.emulate();await turn();const stopped=session.stop();await turn();
  assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
  release(Uint8Array.of(8,0,0,0));await pending;await stopped;
  assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);assert.equal(session.used,false);
 }
});
test('lost emulation acknowledgement recovers without the old load ticket',async()=>{
 const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
  calls.push([op,[...data]]);if(op===0x20)return ack();
  if(op===0x21)return reply({operation:10,state:2});
  if(op===0x24)throw Error('timeout');return reply({ticket:8,operation:15,state:4});
 }});
 await session.load(0,'tag.nfc');await session.status();await assert.rejects(session.emulate(),/timeout/);
 await session.stop();assert.deepEqual(calls.at(-1),[0x22,[]]);assert.equal(session.used,false);
 assert.throws(()=>parseNfcProtocol(reply({operation:44})));
});


test('failed and cancelled loads cannot start profile emulation',async()=>{
 for(const state of [3,4]){
  let emulates=0;const session=new NfcProtocolSession({connected:true,command:async(_,op)=>{
   if(op===0x20)return ack();if(op===0x24){emulates++;return ack();}
   return reply({operation:10,state});
  }});
  await session.load(0,'tag.nfc');await session.status();
  await assert.rejects(session.emulate(),/successfully/);assert.equal(emulates,0);
 }
});

test('Type 4 write requires a completed Type 4 load and uses its own ticket',async()=>{
 const calls=[];let release;
 const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
  calls.push([op,[...data]]);if(op===0x20)return ack();
  if(op===0x21)return reply({operation:14,state:2});
  if(op===0x25)return new Promise(resolve=>release=resolve);
  return reply({ticket:9,operation:20,state:4});
 }});
 await assert.rejects(session.writeType4());await session.load(4,'ndef.nfc');await assert.rejects(session.writeType4());
 await session.status();const pending=session.writeType4();await turn();const stop=session.stop();await turn();
 assert.deepEqual(calls.at(-1),[0x25,[7,0,0,0]]);release(Uint8Array.of(9,0,0,0));await pending;await stop;
 assert.deepEqual(calls.at(-1),[0x22,[9,0,0,0]]);
 const wrong=new NfcProtocolSession({connected:true,command:async(_,op)=>op===0x20?ack():reply({operation:10,state:2})});
 await wrong.load(0,'type2.nfc');await wrong.status();await assert.rejects(wrong.writeType4());
});


test('Type 4 dialog requires file selection, completed load and explicit write confirmation',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];
 link.command=async(_,op)=>{
  calls.push(op);
  if(op===0x40){const name=new TextEncoder().encode('ndef.nfc');return Uint8Array.of(0,1,0,0,10,0,0,0,name.length,...name);}
  if(op===0x20)return ack();if(op===0x21)return reply({operation:14,state:2});
  if(op===0x25)return Uint8Array.of(9,0,0,0);
  return reply({ticket:9,operation:20,state:4});
 };
 try{
  const done=showNfcProtocol(link,true),dialog=body.children[0],q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='4';q('[data-type]').onchange();
  assert.equal(q('[data-write-section]').hidden,true);
  const browse=q('[data-browse]').onclick();await turn();
  body.children[1].querySelector('.picker-items').children[0].onclick();await browse;
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-write-section]').hidden,false);assert.equal(q('[data-write]').disabled,true);
  await q('[data-write]').onclick();assert.equal(calls.includes(0x25),false);
  q('[data-write-confirm]').checked=true;q('[data-write-confirm]').onchange();assert.equal(q('[data-write]').disabled,false);
  await q('[data-write]').onclick();assert.equal(calls.filter(op=>op===0x25).length,1);
  assert.equal(q('[data-write-confirm]').checked,false);
  await q('[data-close]').onclick();await done;
 }finally{globalThis.document=old;}
});


test('eligible completed reads emulate under a new ticket',async()=>{
 for(const [operation,next] of [[0,15],[3,17],[4,16],[6,21],[7,18],[8,22]]){
  const calls=[];
  const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
   calls.push([op,[...data]]);
   if(op===0x20)return ack();
   if(op===0x21)return reply({operation,state:2});
   if(op===0x24)return Uint8Array.of(8,0,0,0);
   return reply({ticket:8,operation:next,state:4});
  }});
  await session.start(operation);await assert.rejects(session.emulate());
  await session.status();await session.emulate();
  assert.equal(session.operation,next);
  assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
  await session.stop();assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }
});
test('failed reads and unsupported read families cannot emulate',async()=>{
 for(const operation of [2,6,8])for(const state of [2,3,4]){
  if(operation!==2&&state===2)continue;
  let emulates=0;
  const session=new NfcProtocolSession({connected:true,command:async(_,op)=>{
   if(op===0x20)return ack();if(op===0x24){emulates++;return ack();}
   return reply({operation,state});
  }});
  await session.start(operation);await session.status();
  await assert.rejects(session.emulate());assert.equal(emulates,0);
 }
});


test('read result dialog exposes identity-only emulation without loading a file',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];
 link.command=async(_,op,data)=>{
  calls.push([op,[...data]]);
  if(op===0x20)return ack();
  if(op===0x21)return reply({operation:4,state:2});
  if(op===0x24)return Uint8Array.of(8,0,0,0);
  return reply({ticket:8,operation:16,state:4});
 };
 try{
  const done=showNfcProtocol(link),query=s=>body.children[0].querySelector(s);
  query('[data-type]').value='4';
  await query('[data-start]').onclick();
  for(let i=0;i<20&&query('[data-emulate]').hidden;i++)await new Promise(resolve=>setTimeout(resolve,5));
  assert.equal(query('[data-emulate]').hidden,false);
  assert.equal(query('[data-emulate]').disabled,false);
  assert.equal(query('[data-emulate]').textContent,'Emulate identity only');
  await query('[data-emulate]').onclick();
  assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
  await query('[data-close]').onclick();await done;
  assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }finally{globalThis.document=previous;}
});


test('NFC-V file loads with its own selector and emulates with a fresh ticket',async()=>{
 const calls=[];
 const session=new NfcProtocolSession({connected:true,command:async(_,op,data)=>{
  calls.push([op,[...data]]);
  if(op===0x20)return ack();
  if(op===0x21)return reply({operation:23,state:2});
  if(op===0x24)return Uint8Array.of(8,0,0,0);
  return reply({ticket:8,operation:21,state:4});
 }});
 await session.load(5,'slix.nfc');
 assert.equal(calls[0][1][0],23);await session.status();
 await assert.rejects(session.writeType4());
 await session.emulate();assert.equal(session.operation,21);
 assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
 await session.stop();assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
});

test('saved Texkom load snapshots the record and uses a fresh emulation ticket',async()=>{
 const record=new Uint8Array(50);record[0]=2;record[33]=12;record[34]=4;record[35]=0x12;
 const calls=[];let state=2,operation=24;
 const link={connected:true,async command(group,command,payload){
  calls.push({group,command,payload:payload.slice()});
  if(command===0x21)return reply({ticket:7,state,operation});
  return Uint8Array.of(command===0x24?8:7,0,0,0);
 }};
 const session=new NfcProtocolSession(link);
 const pending=session.loadTexkom(record);record[35]=0xff;await pending;
 assert.equal(calls[0].payload.length,51);assert.equal(calls[0].payload[0],24);
 assert.equal(calls[0].payload[36],0x12);
 await assert.rejects(session.emulate());
 await session.status();await assert.rejects(session.writeType4());await session.emulate();
 assert.equal(session.operation,22);assert.equal(session.ticket,8);
 assert.equal(calls.at(-1).command,0x24);assert.deepEqual([...calls.at(-1).payload],[7,0,0,0]);
});
test('invalid saved Texkom selections never reach the device',async()=>{
 let calls=0;const session=new NfcProtocolSession({connected:true,command(){calls++;}});
 for(const record of [null,new Uint8Array(49),new Uint8Array(50)])await assert.rejects(session.loadTexkom(record));
 assert.equal(calls,0);assert.equal(session.used,false);
});

test('saved Texkom dialog separates load from emulation and drains the listener on close',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const record=new Uint8Array(50);record[33]=12;record[34]=4;
 const calls=[],link=new EventTarget();link.connected=true;let operation=24,ticket=7;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x20)return ack();
  if(command===0x24){operation=22;ticket=8;return Uint8Array.of(ticket,0,0,0);}
  return reply({ticket,operation,state:command===0x22?4:operation===24?2:1});
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,false,{name:'Saved Texkom',record});dialog=body.children[0];
  const query=selector=>dialog.querySelector(selector);
  assert.equal(query('[data-title]').textContent,'Saved Texkom');
  assert.equal(query('[data-status]').textContent,'Ready to load this saved card.');
  assert.equal(query('[data-start]').textContent,'Load saved card');
  assert.equal(query('[data-type]').disabled,true);assert.equal(calls.length,0);
  await query('[data-start]').onclick();query('[data-refresh]').onclick();await turn();
  assert.equal(calls[0][0],0x20);assert.equal(calls[0][1][0],24);
  assert.equal(query('[data-emulate]').hidden,false);assert.equal(query('[data-emulate]').disabled,false);
  assert.equal(query('[data-emulate]').textContent,'Emulate loaded profile');
  assert.equal(query('[data-write-section]').hidden,true);
  assert.equal(query('[data-status]').textContent,'Profile loaded');
  await query('[data-emulate]').onclick();
  await query('[data-close]').onclick();await done;
  assert.equal(calls.at(-1)[0],0x22);assert.deepEqual(calls.at(-1)[1],[8,0,0,0]);
  assert.ok(dialog.removed);
 }finally{dialog?.close();globalThis.document=previous;}
});

test('Classic saved file loads with selector 25 and starts listener with selector 26',async()=>{
 const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  return command===0x21?reply({operation:25,state:2}):command===0x24?Uint8Array.of(8,0,0,0):ack();
 }});
 await session.load(6,'card.bin');assert.equal(calls[0][1][0],25);
 await session.status();await assert.rejects(session.writeType4());await session.emulate();
 assert.equal(session.ticket,8);assert.equal(session.operation,26);
 assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
});

test('Classic dialog accepts binary picker results and exposes emulation only after load',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('classic.bin');return Uint8Array.of(0,1,0,0,0,4,0,0,name.length,...name);}
  if(command===0x20)return ack();if(command===0x21)return reply({operation:25,state:2});
  if(command===0x24)return Uint8Array.of(9,0,0,0);
  return reply({ticket:9,operation:26,state:4});
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,true);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='6';q('[data-type]').onchange();
  assert.equal(q('[data-start]').disabled,true);assert.equal(q('[data-emulate]').disabled,true);
  const browse=q('[data-browse]').onclick();await turn();
  const rows=body.children[1].querySelector('.picker-items').children;
  assert.equal(rows.length,1);rows[0].onclick();await browse;
  assert.equal(q('[data-filename]').textContent,'classic.bin');
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(calls.find(([command])=>command===0x20)[1][0],25);
  assert.equal(q('[data-status]').textContent,'Profile loaded');
  assert.equal(q('[data-emulate]').disabled,false);assert.equal(q('[data-write-section]').hidden,true);
  await q('[data-emulate]').onclick();await q('[data-close]').onclick();await done;
  assert.deepEqual(calls.at(-1),[0x22,[9,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});

test('Plus saved file uses dedicated load and emulation selectors',async()=>{
 const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);return command===0x21?reply({operation:27,state:2}):command===0x24?Uint8Array.of(8,0,0,0):ack();
 }});
 await session.load(7,'plus.nfc');assert.equal(calls[0][1][0],27);
 await session.status();await assert.rejects(session.writeType4());await session.emulate();
 assert.equal(session.operation,28);assert.equal(session.ticket,8);
 assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
});


test('mutable Plus session saves only after stop and retries a failed copy with a fresh ticket',async()=>{
 const calls=[];let ticket=7,operation=27,state=2;
 const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){state=4;return reply({ticket,operation,state});}
  if(payload[0]===29||payload[0]===30){operation=payload[0];ticket++;state=1;}
  return Uint8Array.of(ticket,0,0,0);
 }});
 await assert.rejects(session.savePlus());
 await session.load(7,'plus.nfc');await session.status();await session.emulate(true);
 assert.deepEqual(calls.at(-1),[0x20,[29,7,0,0,0]]);
 await assert.rejects(session.savePlus());await session.stop();
 await session.savePlus();assert.deepEqual(calls.at(-1),[0x20,[30,8,0,0,0]]);
 state=3;await session.status();await session.savePlus();
 assert.deepEqual(calls.at(-1),[0x20,[30,9,0,0,0]]);
 state=2;await session.status();await assert.rejects(session.savePlus());
});

test('mutable NFC-V session saves only after stop and retries a failed copy with a fresh ticket',async()=>{
 const calls=[];let ticket=7,operation=23,state=2;
 const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){state=4;return reply({ticket,operation,state});}
  if(payload[0]===40||payload[0]===41){operation=payload[0];ticket++;state=1;}
  return Uint8Array.of(ticket,0,0,0);
 }});
 await assert.rejects(session.saveSession());
 await session.load(5,'slix.nfc');await session.status();await session.emulate(true);
 assert.deepEqual(calls.at(-1),[0x20,[40,7,0,0,0]]);
 await assert.rejects(session.saveSession());await session.stop();
 await session.saveSession();assert.deepEqual(calls.at(-1),[0x20,[41,8,0,0,0]]);
 state=3;await session.status();await session.saveSession();
 assert.deepEqual(calls.at(-1),[0x20,[41,9,0,0,0]]);
 state=2;await session.status();await assert.rejects(session.saveSession());
});

test('mutable emulation rejects non-Plus and failed Plus profiles',async()=>{
 const session=new NfcProtocolSession({connected:true,command:async()=>ack()});
 for(const operation of [14,25,27]){
  session.operation=operation;session.ticket=7;session.completed=operation!==27;
  await assert.rejects(session.emulate(true));
 }
});


test('Plus dialog exposes session changes after load and saves a copy after stopping',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=27,state=2;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('plus.nfc');return Uint8Array.of(0,1,0,0,0,4,0,0,name.length,...name);}
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){state=4;return reply({ticket,operation,state});}
  if(payload[0]===29||payload[0]===30){operation=payload[0];ticket++;state=operation===30?2:1;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,true);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='7';q('[data-type]').onchange();
  assert.equal(q('[data-mutable-section]').hidden,true);assert.equal(q('[data-save-session]').hidden,true);
  const browse=q('[data-browse]').onclick();await turn();
  body.children[1].querySelector('.picker-items').children[0].onclick();await browse;
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-mutable-section]').hidden,false);assert.equal(q('[data-mutable]').checked,false);
  q('[data-mutable]').checked=true;await q('[data-emulate]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[29,7,0,0,0]]);
  await q('[data-stop]').onclick();
  assert.equal(q('[data-save-session]').hidden,false);assert.equal(q('[data-save-session]').disabled,false);
  await q('[data-save-session]').onclick();state=3;q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-status]').textContent,'Save failed — retry available');
  assert.equal(q('[data-save-session]').hidden,false);assert.equal(q('[data-save-session]').disabled,false);
  const failedTicket=ticket;
  await q('[data-save-session]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[30,failedTicket,0,0,0]]);
  q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-status]').textContent,'Session copy saved');assert.equal(q('[data-save-session]').hidden,true);
  await q('[data-close]').onclick();await done;assert.ok(dialog.removed);
 }finally{dialog?.close();globalThis.document=old;}
});


test('NFC-V dialog exposes session changes after load and saves a copy after stopping',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=23,state=2;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('slix.nfc');return Uint8Array.of(0,1,0,0,0,4,0,0,name.length,...name);}
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){state=4;return reply({ticket,operation,state});}
  if(payload[0]===40||payload[0]===41){operation=payload[0];ticket++;state=operation===41?2:1;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,true);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='5';q('[data-type]').onchange();
  assert.equal(q('[data-mutable-section]').hidden,true);assert.equal(q('[data-save-session]').hidden,true);
  const browse=q('[data-browse]').onclick();await turn();
  body.children[1].querySelector('.picker-items').children[0].onclick();await browse;
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-plus-write-section]').hidden,true);
  assert.match(q('[data-notice]').textContent,/Enable session changes/);
  assert.equal(q('[data-mutable-section]').hidden,false);assert.equal(q('[data-mutable]').checked,false);
  q('[data-mutable]').checked=true;await q('[data-emulate]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[40,7,0,0,0]]);
  await q('[data-stop]').onclick();
  assert.equal(q('[data-save-session]').hidden,false);assert.equal(q('[data-save-session]').disabled,false);
  await q('[data-save-session]').onclick();state=3;q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-status]').textContent,'Save failed — retry available');
  assert.equal(q('[data-save-session]').hidden,false);assert.equal(q('[data-save-session]').disabled,false);
  const failedTicket=ticket;
  await q('[data-save-session]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[41,failedTicket,0,0,0]]);
  q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-status]').textContent,'Session copy saved');assert.equal(q('[data-save-session]').hidden,true);
  await q('[data-close]').onclick();await done;assert.ok(dialog.removed);
 }finally{dialog?.close();globalThis.document=old;}
});


test('lost Plus save acknowledgement recovers the actual ticket before retry',async()=>{
 const calls=[];let ticket=7,operation=27,state=2,loseReply=true;
 const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){if(state===1)state=4;return reply({ticket,operation,state});}
  if(payload[0]===29||payload[0]===30){operation=payload[0];ticket++;state=1;}
  if(operation===30&&loseReply){loseReply=false;state=3;throw Error('reply lost');}
  return Uint8Array.of(ticket,0,0,0);
 }});
 await session.load(7,'plus.nfc');await session.status();await session.emulate(true);await session.stop();
 await assert.rejects(session.savePlus(),/reply lost/);assert.equal(session.ticket,0);
 await session.stop();assert.deepEqual(calls.at(-1),[0x22,[]]);
 assert.equal(session.ticket,9);assert.equal(session.operation,30);assert.equal(session.state,3);
 await session.savePlus();assert.deepEqual(calls.at(-1),[0x20,[30,9,0,0,0]]);
});


test('lost NFC-V save acknowledgement recovers the actual ticket before retry',async()=>{
 const calls=[];let ticket=7,operation=23,state=2,loseReply=true;
 const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){if(state===1)state=4;return reply({ticket,operation,state});}
  if(payload[0]===40||payload[0]===41){operation=payload[0];ticket++;state=1;}
  if(operation===41&&loseReply){loseReply=false;state=3;throw Error('reply lost');}
  return Uint8Array.of(ticket,0,0,0);
 }});
 await session.load(5,'slix.nfc');await session.status();await session.emulate(true);await session.stop();
 await assert.rejects(session.saveSession(),/reply lost/);assert.equal(session.ticket,0);
 await session.stop();assert.deepEqual(calls.at(-1),[0x22,[]]);
 assert.equal(session.ticket,9);assert.equal(session.operation,41);assert.equal(session.state,3);
 await session.saveSession();assert.deepEqual(calls.at(-1),[0x20,[41,9,0,0,0]]);
});


test('Plus physical write requires a completed Plus load and uses the selected transport',async()=>{
 for(const encrypted of [true,false]){
  const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
   calls.push([command,[...payload]]);return command===0x21?reply({operation:27,state:2}):ack();
  }});
  await assert.rejects(session.writePlus(encrypted));await session.load(7,'plus.nfc');
  await assert.rejects(session.writePlus(encrypted));await session.status();
  await assert.rejects(session.writePlus('plain'));await session.writePlus(encrypted);
  assert.deepEqual(calls.at(-1),[0x20,[encrypted?31:32,7,0,0,0]]);
  await assert.rejects(session.writePlus(encrypted));
 }
});


test('Plus write dialog requires explicit confirmation and drains on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=27;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('plus.nfc');return Uint8Array.of(0,1,0,0,0,4,0,0,name.length,...name);}
  if(command===0x21)return reply({ticket,operation,state:operation===27?2:1});
  if(command===0x22)return reply({ticket,operation,state:4});
  if(payload[0]===31){operation=31;ticket++;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,true);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='7';q('[data-type]').onchange();
  assert.equal(q('[data-plus-write-section]').hidden,true);
  const browse=q('[data-browse]').onclick();await turn();body.children[1].querySelector('.picker-items').children[0].onclick();await browse;
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-plus-write-section]').hidden,false);assert.equal(q('[data-plus-write]').disabled,true);
  let count=calls.length;await q('[data-plus-write]').onclick();assert.equal(calls.length,count);
  q('[data-plus-transport]').value='encrypted';q('[data-plus-confirm]').checked=true;q('[data-plus-confirm]').onchange();
  q('[data-plus-transport]').value='plain';q('[data-plus-transport]').onchange();
  assert.equal(q('[data-plus-confirm]').checked,false);assert.equal(q('[data-plus-write]').disabled,true);
  count=calls.length;await q('[data-plus-write]').onclick();assert.equal(calls.length,count);
  q('[data-plus-transport]').value='encrypted';q('[data-plus-transport]').onchange();
  q('[data-plus-confirm]').checked=true;q('[data-plus-confirm]').onchange();
  assert.equal(q('[data-plus-write]').disabled,false);await q('[data-plus-write]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[31,7,0,0,0]]);assert.equal(q('[data-plus-confirm]').checked,false);
  await q('[data-close]').onclick();await done;assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});


test('ST25TB block write snapshots four bytes after a completed read',async()=>{
 const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);return command===0x21?reply({operation:5,state:2}):ack();
 }});
 const data=Uint8Array.of(1,2,3,4);
 await assert.rejects(session.writeSt25tb(0,data));await session.start(5);await session.status();
 await assert.rejects(session.writeSt25tb(256,data));await assert.rejects(session.writeSt25tb(1,new Uint8Array(3)));
 const pending=session.writeSt25tb(15,data);data.fill(255);await pending;
 assert.deepEqual(calls.at(-1),[0x20,[33,7,0,0,0,15,1,2,3,4]]);
 await assert.rejects(session.writeSt25tb(0,data));
});


test('ST25TB dialog validates hex and confirmation before writing, then stops on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=5;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x21)return reply({ticket,operation,state:operation===5?2:1});
  if(command===0x22)return reply({ticket,operation,state:4});
  if(payload[0]===33){ticket++;operation=33;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='5';q('[data-type]').onchange();assert.equal(q('[data-st-write-section]').hidden,true);
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-st-write-section]').hidden,false);assert.equal(q('[data-st-write]').disabled,true);
  const before=calls.length;await q('[data-st-write]').onclick();assert.equal(calls.length,before);
  q('[data-st-confirm]').checked=true;q('[data-st-confirm]').onchange();
  q('[data-st-block]').value='GG';q('[data-st-bytes]').value='01020304';await q('[data-st-write]').onclick();
  assert.equal(calls.length,before);assert.match(q('[data-status]').textContent,/hexadecimal/);
  for(const field of ['[data-st-block]','[data-st-bytes]']){
   q('[data-st-confirm]').checked=true;q('[data-st-confirm]').onchange();q(field).oninput();
   assert.equal(q('[data-st-confirm]').checked,false);assert.equal(q('[data-st-write]').disabled,true);
   const count=calls.length;await q('[data-st-write]').onclick();assert.equal(calls.length,count);
  }
  q('[data-st-block]').value='0F';q('[data-st-block]').oninput();
  q('[data-st-confirm]').checked=true;q('[data-st-confirm]').onchange();await q('[data-st-write]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[33,7,0,0,0,15,1,2,3,4]]);assert.equal(q('[data-st-confirm]').checked,false);
  await q('[data-close]').onclick();await done;assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});


test('SLIX restore consumes only a completed NFC-V load ticket',async()=>{
 const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);return command===0x21?reply({operation:23,state:2}):ack();
 }});
 await assert.rejects(session.writeSlix());await session.load(5,'slix.nfc');await assert.rejects(session.writeSlix());
 await session.status();await session.writeSlix();assert.deepEqual(calls.at(-1),[0x20,[34,7,0,0,0]]);
 await assert.rejects(session.writeSlix());
});


test('SLIX restore dialog confirms the loaded profile and drains the new ticket on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=23;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('slix.nfc');return Uint8Array.of(0,1,0,0,0,4,0,0,name.length,...name);}
  if(command===0x21)return reply({ticket,operation,state:operation===23?2:1});
  if(command===0x22)return reply({ticket,operation,state:4});
  if(payload[0]===34){operation=34;ticket++;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,true);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='5';q('[data-type]').onchange();
  assert.equal(q('[data-slix-write-section]').hidden,true);
  const browse=q('[data-browse]').onclick();await turn();body.children[1].querySelector('.picker-items').children[0].onclick();await browse;
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-slix-write-section]').hidden,false);assert.equal(q('[data-slix-write]').disabled,true);
  const count=calls.length;await q('[data-slix-write]').onclick();assert.equal(calls.length,count);
  q('[data-slix-confirm]').checked=true;q('[data-slix-confirm]').onchange();
  assert.equal(q('[data-slix-write]').disabled,false);await q('[data-slix-write]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[34,7,0,0,0]]);assert.equal(q('[data-slix-confirm]').checked,false);
  await q('[data-close]').onclick();await done;assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});


test('Ultralight AES write requires a completed load and explicitly selects key copying',async()=>{
 for(const copyKey of [false,true]){
  const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
   calls.push([command,[...payload]]);return command===0x21?reply({operation:10,state:2}):ack();
  }});
  await assert.rejects(session.writeUlAes(copyKey));await session.load(0,'aes.nfc');
  await assert.rejects(session.writeUlAes(copyKey));await session.status();
  await assert.rejects(session.writeUlAes('yes'));await session.writeUlAes(copyKey);
  assert.deepEqual(calls.at(-1),[0x20,[copyKey?36:35,7,0,0,0]]);
  await assert.rejects(session.writeUlAes(copyKey));
 }
});


test('AES write dialog resets confirmation when key copying changes and drains on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=10;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('aes.nfc');return Uint8Array.of(0,1,0,0,0,4,0,0,name.length,...name);}
  if(command===0x21)return reply({ticket,operation,state:operation===10?2:1});
  if(command===0x22)return reply({ticket,operation,state:4});
  if(payload[0]===36){operation=36;ticket++;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,true);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='0';q('[data-type]').onchange();
  assert.equal(q('[data-aes-write-section]').hidden,true);
  const browse=q('[data-browse]').onclick();await turn();body.children[1].querySelector('.picker-items').children[0].onclick();await browse;
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-aes-write-section]').hidden,false);assert.equal(q('[data-aes-write]').disabled,true);
  const count=calls.length;await q('[data-aes-write]').onclick();assert.equal(calls.length,count);
  q('[data-aes-confirm]').checked=true;q('[data-aes-confirm]').onchange();
  assert.equal(q('[data-aes-write]').disabled,false);
  q('[data-aes-copy-key]').checked=true;q('[data-aes-copy-key]').onchange();
  assert.equal(q('[data-aes-confirm]').checked,false);assert.equal(q('[data-aes-write]').disabled,true);
  q('[data-aes-confirm]').checked=true;q('[data-aes-confirm]').onchange();await q('[data-aes-write]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[36,7,0,0,0]]);assert.equal(q('[data-aes-confirm]').checked,false);
  await q('[data-close]').onclick();await done;assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});


test('Classic writes bound UTF-8 input, copy requests and recover lost acknowledgements',async()=>{
 const calls=[];let held;
 const link={connected:true,command:async(f,c,p)=>{held=p;calls.push([f,c,[...p]]);return Uint8Array.of(9,0,0,0);}};
 const session=new NfcProtocolSession(link);
 await assert.rejects(session.writeClassic('../mf.bin'));
 await assert.rejects(session.writeClassic('é'.repeat(257),true));
 await assert.rejects(session.writeClassic('bad\0text',true));
 assert.equal(calls.length,0);
 await session.writeClassic('é'.repeat(256),true);
 assert.equal(calls[0][2].length,513);assert.equal(calls[0][2][0],38);
 assert.equal(session.ticket,9);assert.ok(held.every(v=>v===0));
 await assert.rejects(session.writeClassic('mf.bin'));
 const dump=new NfcProtocolSession(link);await dump.writeClassic('mf.bin');
 assert.deepEqual(calls.at(-1)[2],[37,...new TextEncoder().encode('mf.bin')]);
 const lost=new NfcProtocolSession({connected:true,command:async(f,c,p)=>{
  held=p;if(c===0x20)throw Error('connection lost');return reply({operation:38});
 }});
 await assert.rejects(lost.writeClassic('hello',true));assert.ok(held.every(v=>v===0));
 assert.equal(lost.used,true);assert.equal(lost.ticket,0);
 await lost.stop();assert.equal(lost.operation,38);
});

test('Classic text dialog requires fresh confirmation and cancels its write ticket on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  return command===0x20?ack():reply({operation:38,state:command===0x22?4:1,lines:['Verified 2 / 4 blocks']});
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,false,null,true);dialog=body.children[0];const q=s=>dialog.querySelector(s);
  q('[data-type]').value='1';q('[data-type]').onchange();
  assert.equal(q('[data-file]').hidden,true);assert.equal(q('[data-auth]').hidden,true);
  q('[data-classic-text]').value='Hello';q('[data-classic-text]').oninput();
  await q('[data-start]').onclick();assert.equal(calls.length,0);
  q('[data-classic-confirm]').checked=true;q('[data-classic-confirm]').onchange();
  assert.equal(q('[data-start]').disabled,false);
  q('[data-classic-text]').value='Hello again';q('[data-classic-text]').oninput();
  assert.equal(q('[data-classic-confirm]').checked,false);
  q('[data-classic-confirm]').checked=true;q('[data-classic-confirm]').onchange();
  await q('[data-start]').onclick();
  assert.deepEqual(calls[0],[0x20,[38,...new TextEncoder().encode('Hello again')]]);
  assert.equal(q('[data-classic-text]').value,'');
  q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-lines]').children[0].textContent,'Verified 2 / 4 blocks');
  assert.equal(q('[data-status]').textContent,'Writing and verifying Classic data…');
  await q('[data-close]').onclick();await done;
  assert.deepEqual(calls.at(-1),[0x22,[7,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});

test('Classic dump dialog chooses device files and rejects incorrect dump sizes',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let size=100;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x40){const name=new TextEncoder().encode('mf_test.bin');return Uint8Array.of(0,1,0,0,size&255,(size>>8)&255,0,0,name.length,...name);}
  return command===0x20?ack():reply({operation:37,state:4});
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,false,null,true);dialog=body.children[0];const q=s=>dialog.querySelector(s);
  q('[data-type]').value='0';q('[data-type]').onchange();
  let browse=q('[data-browse]').onclick();await turn();body.children.at(-1).querySelector('.picker-items').children[0].onclick();await browse;
  assert.match(q('[data-status]').textContent,/1,024-byte/);
  q('[data-classic-confirm]').checked=true;await q('[data-start]').onclick();
  assert.equal(calls.some(([command])=>command===0x20),false);
  size=1024;browse=q('[data-browse]').onclick();await turn();body.children.at(-1).querySelector('.picker-items').children[0].onclick();await browse;
  assert.equal(q('[data-classic-confirm]').checked,false);
  q('[data-classic-confirm]').checked=true;q('[data-classic-confirm]').onchange();await q('[data-start]').onclick();
  assert.deepEqual(calls.at(-1),[0x20,[37,...new TextEncoder().encode('mf_test.bin')]]);
  await q('[data-close]').onclick();await done;
 }finally{dialog?.close();globalThis.document=old;}
});

test('saved NFC-V cards use their own load selector and read-only emulation session',async()=>{
 for(const protocol of [5,11]){
  const record=new Uint8Array(50);record[0]=2;record[33]=protocol;record[34]=8;record[35]=0xE0;record[48]=23;
  const calls=[];const session=new NfcProtocolSession({connected:true,command:async(_,command,payload)=>{
   calls.push([command,[...payload]]);
   if(command===0x21)return reply({operation:39,state:2});
   if(command===0x22)return reply({ticket:8,operation:21,state:4});
   return Uint8Array.of(command===0x24?8:7,0,0,0);
  }});
  await assert.rejects(session.loadTexkom(record));
  const pending=session.loadSavedCard(record);record[35]=0;await pending;
  assert.equal(calls[0][1][0],39);assert.equal(calls[0][1][36],0xE0);
  await assert.rejects(session.emulate());await session.status();
  await assert.rejects(session.writeType4());await session.emulate();
  assert.equal(session.operation,21);await session.stop();assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }
});

test('saved NFC-V dialog loads before enabling emulation and cancels on close',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const record=new Uint8Array(50);record[33]=11;record[34]=8;record[48]=23;
 const link=new EventTarget();link.connected=true;const calls=[];let operation=39,ticket=7;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x24){operation=21;ticket=8;}
  if(command===0x21)return reply({operation,ticket,state:2});
  if(command===0x22)return reply({operation,ticket,state:4});
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link,false,{record,name:'Saved SLIX'});dialog=body.children[0];const q=s=>dialog.querySelector(s);
  assert.match(q('[data-notice]').textContent,/read-only/);assert.equal(q('[data-emulate]').disabled,true);
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(calls[0][1][0],39);assert.equal(q('[data-emulate]').disabled,false);
  await q('[data-emulate]').onclick();assert.deepEqual(calls.at(-1),[0x24,[7,0,0,0]]);
  await q('[data-close]').onclick();await done;assert.deepEqual(calls.at(-1),[0x22,[8,0,0,0]]);
 }finally{dialog?.close();globalThis.document=old;}
});

for(const failure of ['state','code'])test(`NFC close preserves terminal ${failure} failure until a second close`,async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const calls=[],link=new EventTarget();link.connected=true;
 link.command=async(_,op)=>{
  calls.push(op);if(op===0x20)return ack();
  const result=reply({state:failure==='state'?3:4,lines:['Session changes in RAM; save failed']});
  if(failure==='code')new DataView(result.buffer).setInt32(8,-1,true);
  return result;
 };
 try{
  let finished=false;const done=showNfcProtocol(link);done.then(()=>finished=true);
  const dialog=body.children[0],q=selector=>dialog.querySelector(selector);q('[data-type]').value='0';
  await q('[data-start]').onclick();await q('[data-close]').onclick();await turn();
  assert.equal(finished,false);assert.equal(dialog.open,true);assert.equal(q('[data-close]').disabled,false);
  assert.match(q('[data-status]').textContent,/Close again/);
  assert.equal(q('[data-lines]').children[0].textContent,'Session changes in RAM; save failed');
  assert.deepEqual(calls,[0x20,0x22]);
  await q('[data-close]').onclick();await done;assert.equal(dialog.removed,true);
  assert.deepEqual(calls,[0x20,0x22]);
 }finally{globalThis.document=previous;}
});

test('NFC close preserves failure from a status request already in flight',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 let release;const calls=[],link=new EventTarget();link.connected=true;
 link.command=async(_,op)=>{calls.push(op);if(op===0x20)return ack();return new Promise(resolve=>release=resolve);};
 try{
  const done=showNfcProtocol(link),dialog=body.children[0],q=s=>dialog.querySelector(s);q('[data-type]').value='0';
  await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  const close=q('[data-close]').onclick();await turn();
  release(reply({state:3,lines:['Storage failed during stop']}));await close;await turn();
  assert.equal(dialog.open,true);assert.match(q('[data-status]').textContent,/Close again/);
  assert.equal(q('[data-lines]').children[0].textContent,'Storage failed during stop');
  assert.deepEqual(calls,[0x20,0x21]);
  await q('[data-close]').onclick();await done;assert.equal(dialog.removed,true);
 }finally{globalThis.document=previous;}
});

for(const terminal of [2,3,4])test(`Classic capture ${terminal} retains pages and explicit save retry`,async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;const calls=[];let ticket=7,operation=42,state=1,saveCount=0;
 link.command=async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x23){const data=new Uint8Array(11);new DataView(data.buffer).setUint32(0,ticket,true);data[6]=16;data[8]=63;data[9]=63;return data;}
  if(command===0x21)return reply({ticket,operation,state});
  if(command===0x22){state=4;return reply({ticket,operation,state});}
  operation=payload[0];
  if(operation===43){ticket++;state=++saveCount===1?3:2;}
  return Uint8Array.of(ticket,0,0,0);
 };
 let dialog;
 try{
  const done=showNfcProtocol(link);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='10';q('[data-type]').onchange();
  await q('[data-start]').onclick();assert.deepEqual(calls.at(-1),[0x20,[42]]);
  if(terminal===4)await q('[data-stop]').onclick();
  else {state=terminal;q('[data-refresh]').onclick();await turn();}
  assert.equal(q('[data-save-session]').hidden,false);assert.equal(q('[data-save-session]').disabled,false);
  assert.equal(q('[data-save-session]').textContent,'Save Classic capture');
  assert.equal(q('[data-detail]').hidden,false);
  await q('[data-details]').onclick();assert.equal(q('[data-page-text]').textContent,'??');
  await q('[data-save-session]').onclick();q('[data-refresh]').onclick();await turn();
  assert.deepEqual(calls.find(([cmd,data])=>cmd===0x20&&data[0]===43),[0x20,[43,7,0,0,0]]);
  assert.equal(q('[data-save-session]').hidden,false);
  await q('[data-save-session]').onclick();q('[data-refresh]').onclick();await turn();
  assert.equal(q('[data-save-session]').hidden,true);
  assert.equal(q('[data-status]').textContent,'Classic capture saved');
  await q('[data-close]').onclick();await done;
 }finally{dialog?.close();globalThis.document=old;}
});

for(const failure of ['timeout','malformed'])test(`Classic cleanup retries ${failure} without discarding its ticket`,async()=>{
 const calls=[];let releases=0;
 const link={connected:true,command:async(_,command,payload)=>{
  calls.push([command,[...payload]]);
  if(command===0x21)return reply({operation:42,state:4});
  if(payload[0]===44){
   if(++releases===1){if(failure==='timeout')throw Error('timeout');return Uint8Array.of(99,0,0,0);}
   return ack();
  }
  return ack();
 }};
 const session=new NfcProtocolSession(link);
 await session.start(10);await assert.rejects(session.releaseClassic(),/Stop/);
 await session.status();await assert.rejects(session.releaseClassic());
 assert.equal(session.ticket,7);assert.equal(session.operation,42);
 await session.releaseClassic();assert.equal(session.ticket,0);assert.equal(session.operation,null);
 assert.deepEqual(calls.slice(-2),[[0x20,[44,7,0,0,0]],[0x20,[44,7,0,0,0]]]);
 const count=calls.length;await session.releaseClassic();assert.equal(calls.length,count);
});

test('Classic dialog stays open after failed release and closes after retry',async()=>{
 const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;let releases=0;
 link.command=async(_,command,payload)=>{
  if(command===0x21)return reply({operation:42,state:2});
  if(command===0x20&&payload[0]===44&&++releases===1)throw Error('cleanup timeout');
  return ack();
 };
 let dialog;
 try{
  const done=showNfcProtocol(link);dialog=body.children[0];const q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='10';await q('[data-start]').onclick();q('[data-refresh]').onclick();await turn();
  await q('[data-close]').onclick();assert.equal(dialog.open,true);
  assert.equal(q('[data-status]').textContent,'cleanup timeout');assert.equal(q('[data-close]').disabled,false);
  await q('[data-close]').onclick();await done;assert.equal(releases,2);assert.ok(dialog.removed);
 }finally{dialog?.close();globalThis.document=old;}
});

test('Type 4 creation requires explicit confirmation and obtains a new operation ticket',async()=>{
 const calls=[],session=new NfcProtocolSession({command:async(cat,op,payload)=>{calls.push([cat,op,...payload]);return Uint8Array.of(7,0,0,0);}});
 for(const confirmation of [false,undefined,1,'yes'])await assert.rejects(session.createType4(confirmation),/Confirm/);
 assert.equal(calls.length,0);await session.createType4(true);
 assert.equal(session.operation,46);assert.equal(session.ticket,7);assert.equal(session.used,true);
 assert.deepEqual(calls[0].slice(-2),[46,1]);
 await assert.rejects(session.createType4(true),/Confirm/);assert.equal(calls.length,1);
 const result=new Uint8Array(492);new DataView(result.buffer).setUint32(0,7,true);result[5]=2;result[6]=46;
 assert.equal(parseNfcProtocol(result,7,46).state,2);
});

test('SLIX credentials serialize exact slots, reject malformed input and wipe transport buffer',async()=>{
 let sent,retained;
 const session=new NfcProtocolSession({command:async(_,op,data)=>{assert.equal(op,0x20);sent=[...data];retained=data;return ack();}});
 await assert.rejects(session.start(6,{slix:['123','', '', '', '']}),/eight/);
 assert.equal(session.used,false);
 await session.start(6,{slix:['01020304','','aabbccdd','','00000000']});
 assert.deepEqual(sent,[6,21,1,2,3,4,0,0,0,0,170,187,204,221,0,0,0,0,0,0,0,0]);
 assert.ok(retained.every(value=>value===0));
 let failedBuffer;
 const failed=new NfcProtocolSession({command:async(_,op,data)=>{failedBuffer=data;throw Error('lost');}});
 await assert.rejects(failed.start(6,{slix:['01020304','','','','']}),/lost/);
 assert.ok(failedBuffer.every(value=>value===0));
});
test('SLIX dialog clears passwords on selection change, clear button and disconnect',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};
 const link=new EventTarget();link.connected=true;link.command=async()=>{throw Error('must not send');};
 try{
  const done=showNfcProtocol(link),dialog=body.children[0],q=selector=>dialog.querySelector(selector);
  q('[data-type]').value='6';q('[data-type]').onchange();
  assert.equal(q('[data-slix-auth]').hidden,false);
  q('[data-slix-key-0]').value='01020304';q('[data-slix-clear]').onclick();assert.equal(q('[data-slix-key-0]').value,'');
  q('[data-slix-key-1]').value='01020304';q('[data-type]').value='0';q('[data-type]').onchange();
  assert.equal(q('[data-slix-key-1]').value,'');assert.equal(q('[data-slix-auth]').hidden,true);
  q('[data-slix-key-2]').value='01020304';link.connected=false;link.dispatchEvent(new Event('disconnected'));await done;
  assert.equal(q('[data-slix-key-2]').value,'');
 }finally{globalThis.document=previous;}
});
