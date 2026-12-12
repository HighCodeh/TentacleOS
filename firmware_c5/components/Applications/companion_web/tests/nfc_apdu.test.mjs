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
import {ApduSession,apduSelectAid,apduHex,parseApduStatus,parseApduHistory} from '../src/nfc_apdu.mjs';
function status(active=true){const bytes=new Uint8Array(68);bytes[0]=7;bytes[4]=Number(active);bytes[5]=active?4:0;return bytes;}
const ack=()=>Uint8Array.of(7,0,0,0);
test('APDU status validates lengths, flags, ticket and copies sliced payloads',()=>{
 const bytes=status();bytes[17]=2;bytes[25]=0xab;bytes[26]=0xcd;new DataView(bytes.buffer).setInt32(8,-1,true);
 const padded=new Uint8Array(80);padded.set(bytes,3);const result=parseApduStatus(padded.subarray(3,71),7);
 assert.deepEqual([...result.identifier],[0xab,0xcd]);assert.equal(result.error,-1);padded.fill(0);assert.equal(result.identifier[0],0xab);
 for(const [offset,value] of [[0,8],[4,2],[5,8],[7,8],[16,13],[17,11],[18,33],[67,1]]){const bad=bytes.slice();bad[offset]=value;assert.throws(()=>parseApduStatus(bad,7));}
 assert.throws(()=>parseApduStatus(bytes.subarray(0,67)));assert.throws(()=>parseApduStatus([]));
});
test('APDU history preserves all maximum TX/RX bytes with strict envelope checks',()=>{
 const bytes=new Uint8Array(1050),view=new DataView(bytes.buffer);bytes[0]=7;view.setUint16(16,256,true);view.setUint16(18,768,true);view.setUint16(20,0x9000,true);bytes[22]=4;bytes[23]=7;bytes[26]=0xaa;bytes[1049]=0xbb;
 const result=parseApduHistory(bytes,7);assert.equal(result.tx.length,256);assert.equal(result.rx.length,768);assert.equal(result.sw,0x9000);assert.equal(result.rx.at(-1),0xbb);assert.equal(result.recovered,true);
 for(const [offset,value] of [[0,8],[17,2],[19,4],[22,5],[23,8],[25,1]]){const bad=bytes.slice();bad[offset]=value;assert.throws(()=>parseApduHistory(bad,7));}
 assert.throws(()=>parseApduHistory(bytes.subarray(0,25),7));assert.throws(()=>parseApduHistory(bytes.subarray(0,-1),7));
});
test('APDU input rejects partial, overlong and non-hex commands',()=>{
 assert.deepEqual([...apduHex('00 A4 04 00')],[0,0xa4,4,0]);assert.equal(apduHex('AA'.repeat(256)).length,256);
 for(const text of ['', '00A4040','00A4040Z','AA'.repeat(257),null,'0x00A40400'])assert.throws(()=>apduHex(text));
});
test('APDU close drains a pending start and uses its acknowledged ticket',async()=>{
 let resolveStart;const calls=[];const link={connected:true,async command(cat,command,payload){calls.push([cat,command,[...payload]]);if(command===0x30)return await new Promise(resolve=>resolveStart=resolve);return status(false);}};
 const session=new ApduSession(link),start=session.start();await Promise.resolve();const stop=session.stop();resolveStart(ack());await start;assert.equal((await stop).active,false);
 assert.deepEqual(calls,[[0x12,0x30,[]],[0x12,0x32,[7,0,0,0]]]);await assert.rejects(session.status());assert.equal(session.used,false);
});
test('APDU lost start acknowledgement recovers through empty STOP; failed stop is retryable',async()=>{
 let stops=0;const link={connected:true,async command(cat,command,payload){if(command===0x30)throw Error('lost');assert.equal(payload.length,0);if(++stops===1)throw Error('busy');return status(false);}};
 const session=new ApduSession(link);await assert.rejects(session.start());await assert.rejects(session.stop());assert.equal(session.used,true);await session.stop();assert.equal(session.used,false);
});
test('APDU sends explicit confirmation and clears temporary command buffers',async()=>{
 let captured;const link={connected:true,async command(cat,command,payload){if(command===0x30)return ack();captured=payload;assert.deepEqual([...payload],[7,0,0,0,1,0,0xa4,4,0]);return new Uint8Array();}};
 const session=new ApduSession(link);await session.start();await session.submit('00 A4 04 00',true);assert.ok(captured.every(value=>value===0));await assert.rejects(session.submit('00A40400',1));
});
test('APDU disconnect does not submit a stop to a disconnected transport',async()=>{
 const link={connected:true,async command(){return ack();}},session=new ApduSession(link);await session.start();link.connected=false;assert.equal(await session.stop(),null);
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


import {showNfcApdu} from '../src/nfc_apdu_dialog.mjs';
test('APDU dialog closes without starting a radio and removes its disconnect listener',async()=>{
 const old=globalThis.document;let dialog;const listeners=new Map();
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};
 const link={connected:true,command(){throw Error('Unexpected radio command');},addEventListener(name,callback){listeners.set(name,callback);},removeEventListener(name){listeners.delete(name);}};
 try{const done=showNfcApdu(link);assert.equal(dialog.querySelector('[data-send]').disabled,true);await dialog.querySelector('[data-close]').onclick();await done;assert.equal(dialog.removed,true);assert.equal(listeners.size,0);}finally{globalThis.document=old;}
});
test('APDU dialog Close during start stops the acknowledged session before removing UI',async()=>{
 const old=globalThis.document;let dialog,resolveStart;const calls=[];
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};
 const link={connected:true,addEventListener(){},removeEventListener(){},async command(cat,command,payload){calls.push([command,[...payload]]);if(command===0x30)return await new Promise(resolve=>resolveStart=resolve);return status(false);}};
 try{const done=showNfcApdu(link);const started=dialog.querySelector('[data-start]').onclick();await turn();const closing=dialog.querySelector('[data-close]').onclick();assert.equal(dialog.removed,undefined);resolveStart(ack());await started;await closing;await done;assert.deepEqual(calls,[[0x30,[]],[0x32,[7,0,0,0]]]);assert.equal(dialog.removed,true);}finally{globalThis.document=old;}
});

test('Custom AID builds the native SELECT-by-name command with Le',()=>{
 assert.equal(apduSelectAid('d2 76 00 00 85 01 01'),'00 A4 04 00 07 D2 76 00 00 85 01 01 00');
 assert.equal(apduHex(apduSelectAid('AB'.repeat(16))).length,22);
 assert.equal(apduSelectAid('00'),'00 A4 04 00 01 00 00');
 for(const invalid of ['',null,'A','GG','AB'.repeat(17)])assert.throws(()=>apduSelectAid(invalid));
});

test('APDU dialog reconnect waits for cleanup and does not restart after failed Stop',async()=>{
 const oldDocument=globalThis.document,oldTimeout=globalThis.setTimeout,oldClear=globalThis.clearTimeout;
 let dialog,failStop=true;const calls=[];
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};
 globalThis.setTimeout=()=>1;globalThis.clearTimeout=()=>{};
 const link={connected:true,addEventListener(){},removeEventListener(){},async command(cat,command){calls.push(command);if(command===0x30)return ack();if(command===0x32&&failStop)throw Error('Still stopping');return status(false);}};
 try{
  const done=showNfcApdu(link);await dialog.querySelector('[data-start]').onclick();
  await dialog.querySelector('[data-reconnect]').onclick();assert.deepEqual(calls,[0x30,0x32]);assert.match(dialog.querySelector('[data-message]').textContent,/Still stopping/);
  failStop=false;await dialog.querySelector('[data-reconnect]').onclick();assert.deepEqual(calls,[0x30,0x32,0x32,0x30]);
  await dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=oldDocument;globalThis.setTimeout=oldTimeout;globalThis.clearTimeout=oldClear;}
});
test('APDU AID preparation does not transmit and invalid input leaves command unchanged',async()=>{
 const old=globalThis.document;let dialog;
 globalThis.document={createElement:tag=>new Element(tag),body:{append(node){dialog=node;}}};
 const link={connected:true,addEventListener(){},removeEventListener(){},command(){throw Error('Unexpected radio command');}};
 try{
  const done=showNfcApdu(link);dialog.querySelector('[data-aid]').value='A0 00';dialog.querySelector('[data-confirm]').checked=true;
  dialog.querySelector('[data-select-aid]').onclick();assert.equal(dialog.querySelector('[data-command]').value,'00 A4 04 00 02 A0 00 00');assert.equal(dialog.querySelector('[data-confirm]').checked,false);
  dialog.querySelector('[data-aid]').value='Z';dialog.querySelector('[data-select-aid]').onclick();assert.equal(dialog.querySelector('[data-command]').value,'00 A4 04 00 02 A0 00 00');assert.match(dialog.querySelector('[data-message]').textContent,/AID/);
  await dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=old;}
});

test('APDU retires a pending start permanently across reconnection',async()=>{
 let resolve;const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;return await new Promise(done=>resolve=done);};
 const session=new ApduSession(link),pending=session.start();await Promise.resolve();
 link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
 resolve(ack());await assert.rejects(pending,/connection ended/);assert.equal(session.ticket,0);
 assert.equal(await session.stop(),null);assert.equal(calls,1);session.dispose();
});
test('APDU rejects queued work and late replies after connection replacement',async()=>{
 let resolve;const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;if(calls===1)return ack();return await new Promise(done=>resolve=done);};
 const session=new ApduSession(link);await session.start();
 const pending=session.status(),queued=session.status();
 const rejected=Promise.all([assert.rejects(pending,/connection ended/),assert.rejects(queued,/connection ended/)]);
 await Promise.resolve();link.dispatchEvent(new Event('disconnected'));resolve(status());await rejected;
 assert.equal(calls,2);assert.equal(await session.stop(),null);session.dispose();
});
