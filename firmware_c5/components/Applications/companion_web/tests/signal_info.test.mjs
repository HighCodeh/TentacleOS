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
import {parseSignalHeader,showSignalInfo,formatSignalRows} from '../src/signal_info.mjs';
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


function fixture(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};const link=new EventTarget();link.connected=true;link.command=command;return {body,link,restore(){globalThis.document=old;}};}


const turn=()=>new Promise(resolve=>setImmediate(resolve));
const encode=text=>new TextEncoder().encode(text);
const header='Filetype: Flipper SubGhz Key File\nVersion: 1\nFrequency: 433920000\nProtocol: Princeton\nKey: 00 00 00 00 00 55 55 03\n';
test('signal metadata retains keys and protocol fields without decoding RAW pulses',()=>{
 const info=parseSignalHeader(encode(header+'TE: 465\nGuard_time: 31\n'));assert.deepEqual(info.rows.at(-1),['Guard_time','31']);assert.equal(info.rows[4][1],'00 00 00 00 00 55 55 03');
 const raw=parseSignalHeader(encode('Filetype: Flipper SubGhz RAW File\nProtocol: RAW\nRAW_Data: '+ '-100 200 '.repeat(300)));assert.equal(raw.raw,true);assert.equal(raw.rows.length,2);
 const partial=parseSignalHeader(encode(header+'TE: 4'),{partial:true});assert.equal(partial.rows.length,5);
});
test('native format-only capture previews without inventing a key',()=>{
 const file='Filetype: High Boy SubGhz File\nVersion: 1\nFrequency: 433920000\nPreset: 1\nProtocol: FramingOnly\nBit: 56\nCapture: Format only\n';
 const info=parseSignalHeader(encode(file));
 assert.equal(info.raw,false);
 assert.deepEqual(formatSignalRows(info.rows).slice(-3),[['Protocol','FramingOnly'],['Bits','56'],['Capture','Format only']]);
 assert.throws(()=>parseSignalHeader(encode(file.replace('SubGhz File','SubGhz File fake'))));
});
test('signal metadata rejects malformed and oversized headers',()=>{
 for(const bytes of [encode('Protocol: Princeton'),Uint8Array.of(0),new Uint8Array(4097),encode(header+'Big: '+'x'.repeat(257)),encode(header+'X: y\n'.repeat(33)),Uint8Array.of(0xff)])assert.throws(()=>parseSignalHeader(bytes));
});
test('signal preview reads bounded prefix and never starts transmission',async()=>{
 const calls=[],bytes=encode(header.padEnd(4096,' ')),env=fixture(async(cat,op,payload)=>{calls.push(op);assert.equal(cat,0);assert.equal(op,0x42);const view=new DataView(payload.buffer,payload.byteOffset,payload.byteLength);return bytes.slice(view.getUint32(0,true),view.getUint32(0,true)+view.getUint16(4,true));});
 try{const done=showSignalInfo(env.link,{name:'signal.sub',path:'/sdcard/subghz/signal.sub',size:10000000}),d=env.body.children[0];await turn();assert.equal(d.querySelector('[data-fields]').children.length,5);assert.match(d.querySelector('[data-status]').textContent,/4 KiB/);d.querySelector('[data-close]').onclick();await done;assert.ok(calls.length>0);}finally{env.restore();}
});
for(const disconnected of [true,false])test(`signal preview drains file read on close/disconnect ${disconnected}`,async()=>{
 let release,finished=false;const env=fixture(()=>new Promise(r=>release=r));
 try{const done=showSignalInfo(env.link,{name:'a.sub',path:'/sdcard/subghz/a.sub',size:header.length}).then(()=>finished=true),d=env.body.children[0];if(disconnected)env.link.dispatchEvent(new Event('disconnected'));else d.querySelector('[data-close]').onclick();await turn();assert.equal(finished,false);release(encode(header));await done;assert.ok(d.removed);assert.equal(d.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});

test('shared signal fields preserve large keys and unknown protocol fields',()=>{
 const rows=[['Key','00 00 00 00 00 55 55 03'],['Frequency','433920000'],['Bit','24'],['TE','465'],['Guard_time','31'],['Other','<field>']];
 assert.deepEqual(formatSignalRows(rows),[['Key','0x00555503'],['Frequency','433.92 MHz'],['Bits','24'],['TE','465 µs'],['Guard time','TE × 31'],['Other','<field>']]);
 assert.equal(rows[0][1],'00 00 00 00 00 55 55 03');
 assert.equal(formatSignalRows([['Key','FF EE DD CC BB AA 99 88 77 66 55 44 33 22 11 00']])[0][1],'0xFFEEDDCCBBAA99887766554433221100');
 for(const value of ['unknown','0x00555503','AA ? BB','F'])assert.equal(formatSignalRows([['Key',value]])[0][1],value);
 assert.equal(formatSignalRows([['Key','00 00']])[0][1],'0x00000000');
});

test('native details preserve firmware output and drain Close while describing',async()=>{
 let release,finished=false;const calls=[],env=fixture(async(cat,op,payload)=>{
  calls.push([cat,op]);if(cat===0)return encode(header);
  assert.equal(cat,9);assert.equal(op,0x18);assert.deepEqual(payload,encode(header));
  return new Promise(resolve=>release=resolve);
 });
 try{
  const done=showSignalInfo(env.link,{name:'a.sub',path:'/sdcard/subghz/a.sub',size:header.length}).then(()=>finished=true),d=env.body.children[0];await turn();
  assert.equal(d.querySelector('[data-describe]').disabled,false);
  const request=d.querySelector('[data-describe]').onclick();await turn();
  d.querySelector('[data-close]').onclick();await turn();assert.equal(finished,false);
  release(encode('Princeton 24bit\nYek:0x00C0AAAA'));await request;await done;
  assert.equal(d.removed,true);assert.deepEqual(calls,[[0,0x42],[9,0x18]]);
 }finally{env.restore();}
});
test('native details show protocol text literally and keep file fields after errors',async()=>{
 let bad=false;const env=fixture(async(cat)=>cat===0?encode(header):bad?Uint8Array.of(0):encode('Princeton 24bit\nYek:0x00C0AAAA\nSn:0x05555 Btn:03 (8b)\nTe:465us  GT:Te*31\n<text>'));
 try{
  const done=showSignalInfo(env.link,{name:'a.sub',path:'/sdcard/subghz/a.sub',size:header.length}),d=env.body.children[0];await turn();
  await d.querySelector('[data-describe]').onclick();assert.match(d.querySelector('[data-description]').textContent,/Yek:0x00C0AAAA/);assert.match(d.querySelector('[data-description]').textContent,/<text>/);
  bad=true;await d.querySelector('[data-describe]').onclick();assert.match(d.querySelector('[data-description]').textContent,/unavailable/);assert.equal(d.querySelector('[data-fields]').children.length,5);
  d.querySelector('[data-close]').onclick();await done;
 }finally{env.restore();}
});
