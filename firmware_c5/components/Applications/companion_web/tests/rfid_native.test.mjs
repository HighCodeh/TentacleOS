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
import {RfidSession,parseRfidCatalog,parseRfidStatus,encodeRfidRequest,formatRfidTimer,rfidFileRequest,rfidRawPairFile} from '../src/rfid_native.mjs';
import {showRfidNative} from '../src/rfid_native_dialog.mjs';
const catalogBytes=()=>Uint8Array.from([1,26,...Array.from({length:26},(_,i)=>[i,5,1,3,...new TextEncoder().encode(`P${String(i).padStart(2,'0')}`)]).flat()]);
const catalog=parseRfidCatalog(catalogBytes());
const ticket=()=>Uint8Array.of(7,0,0,0);
function frame({stage=7,operation=0,active=false,record=true,files=[]}={}){const names=files.flatMap(name=>{const bytes=new TextEncoder().encode(name);return [bytes.length,...bytes];});const b=new Uint8Array(24+(record?5:0)+names.length);b.set([1,stage,operation,(active?1:0)|(record?2:0),7]);b[20]=0;b[21]=record?5:0;b[22]=files.length;b.set(names,24+(record?5:0));return b;}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function linkWith(command){const link=new EventTarget();link.connected=true;link.command=command;return link;}
function session(command){const s=new RfidSession(linkWith(command));s.catalog=catalog;return s;}
test('RFID catalog preserves all native IDs, size, flags and rejects truncation/duplicates',()=>{
 assert.equal(catalog.length,26);for(let i=0;i<catalogBytes().length;i++)assert.throws(()=>parseRfidCatalog(catalogBytes().slice(0,i)));
 for(const [offset,value] of [[0,2],[1,25],[2,1],[3,0],[3,33],[4,0],[4,4],[5,21]]){const b=catalogBytes();b[offset]=value;assert.throws(()=>parseRfidCatalog(b));}
});
test('RFID request encodes complete bytes, native file cursor and bounded time',()=>{
 const b=encodeRfidRequest({operation:'write',protocol:0,data:Uint8Array.of(1,2,3,4,5),target:1,timeout:12345},catalog);
 assert.deepEqual([...b.slice(0,4)],[1,2,0,1]);assert.equal(new DataView(b.buffer).getUint32(4,true),12345);assert.deepEqual([...b.slice(12)],[1,2,3,4,5]);
 for(const name of ['../x.rfid','/a.rfid','.a.rfid','x','a\\b.rfid','a:0.rfid','x*.rfid','?.rfid','a\0.rfid','a'.repeat(59)+'.rfid'])assert.throws(()=>encodeRfidRequest({operation:'load',name},catalog));
 for(const timeout of [-1,120001,NaN,1.2,0])assert.throws(()=>encodeRfidRequest({operation:'read',timeout},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'emulate',protocol:0,data:new Uint8Array(4)},catalog));
 assert.equal(encodeRfidRequest({operation:'list'},catalog).length,12);
});
test('RFID RAW capture/replay and EM4305 memory requests use the shared wire contract',()=>{
 const capture=encodeRfidRequest({operation:'rawCapture',protocol:253,archive:true,folder:'',name:'Tag.ask.raw',timeout:5000},catalog);
 assert.deepEqual([...capture.slice(0,4)],[3,28,253,0]);assert.equal(capture[8],0);assert.equal(capture[9],11);assert.equal(capture[10],0);
 const replay=encodeRfidRequest({operation:'rawEmulate',archive:true,folder:'',name:'Tag.ask.raw',timeout:5000},catalog);
 assert.deepEqual([...replay.slice(0,4)],[3,29,255,0]);
 const password=Uint8Array.of(0x78,0x56,0x34,0x12),read=Uint8Array.of(...password,4);
 const readRequest=encodeRfidRequest({operation:'em4305Read',target:1,data:read,timeout:5000},catalog);
 assert.deepEqual([...readRequest.slice(0,4)],[1,30,255,1]);assert.deepEqual([...readRequest.slice(12)],[...read]);
 const write=Uint8Array.of(...read,0xef,0xbe,0xad,0xde),writeRequest=encodeRfidRequest({operation:'em4305Write',target:1,data:write,timeout:5000},catalog);
 assert.deepEqual([...writeRequest.slice(0,4)],[1,31,255,1]);assert.deepEqual([...writeRequest.slice(12)],[...write]);
 assert.throws(()=>encodeRfidRequest({operation:'rawCapture',protocol:253,archive:true,folder:'',name:'Tag.psk.raw'},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'em4305Read',target:1,data:Uint8Array.of(1,2,3),timeout:5000},catalog));
});
test('RFID status validates ticket, complete record, file pages and copies slices',()=>{
 const original=frame(),storage=new Uint8Array(original.length+4);storage.set(original,2);const bytes=storage.subarray(2,-2);
 const result=parseRfidStatus(bytes,7,catalog);bytes[24]=9;assert.equal(result.record.data[0],0);
 for(let n=0;n<original.length;n++)assert.throws(()=>parseRfidStatus(original.slice(0,n),7,catalog));
 for(const [offset,value] of [[0,2],[1,10],[2,7],[3,8],[4,8],[20,26],[21,4],[22,9],[23,2]]){const b=frame();b[offset]=value;assert.throws(()=>parseRfidStatus(b,7,catalog));}
 assert.deepEqual(parseRfidStatus(frame({operation:5,record:false,files:['A.rfid','B.rfid']}),7,catalog).files,['A.rfid','B.rfid']);
 assert.throws(()=>parseRfidStatus(frame({operation:5,record:false,files:['A.rfid','A.rfid']}),7,catalog));
});
test('RFID stop drains pending start, checks release and never repeats mutation',async()=>{
 let release,stops=0;const calls=[];const s=session(async(_,op,p)=>{calls.push(op);if(op===0x20)return new Promise(resolve=>release=resolve);assert.deepEqual(p,ticket());return Uint8Array.of(stops++?0:1);});
 const start=s.start({operation:'read'});await turn();const stop=s.stop({wait:async()=>{}});release(ticket());await start;await stop;
 assert.deepEqual(calls,[0x20,0x22,0x22]);assert.equal(s.attempted,false);s.dispose();
});
test('RFID uncertain start uses session cleanup and malformed stop stays retryable',async()=>{
 let response=2,starts=0;const s=session(async(_,op,p)=>{if(op===0x20){starts++;throw Error('lost');}assert.equal(p.length,0);return Uint8Array.of(response);});
 await assert.rejects(s.start({operation:'read'}));await assert.rejects(s.start({operation:'read'}));await assert.rejects(s.stop());assert.equal(s.attempted,true);
 response=0;await s.stop();assert.equal(starts,1);s.dispose();
});
test('RFID stop before queued start prevents RF and copied request ignores caller mutation',async()=>{
 let calls=0;const s=session(async()=>{calls++;return ticket();});const work=s.start({operation:'read'}),stop=s.stop();await assert.rejects(work);await stop;assert.equal(calls,0);s.dispose();
 let payload;const t=session(async(_,op,p)=>{payload=p;return ticket();});const data=Uint8Array.of(1,2,3,4,5);const pending=t.start({operation:'emulate',protocol:0,data});data.fill(9);await pending;assert.equal(payload[12],1);t.dispose();
});
for(const op of ['start','status','stop'])test(`RFID ${op} ignores pending completion after disconnect/reconnect`,async()=>{
 let release;const s=session(async()=>new Promise(resolve=>release=resolve));s.ticket=op==='start'?0:7;s.attempted=op!=='start';
 const p=op==='start'?s.start({operation:'read'}):op==='status'?s.status():s.stop();await turn();s.link.dispatchEvent(new Event('disconnected'));s.link.connected=true;
 release(op==='start'?ticket():op==='status'?frame():Uint8Array.of(0));await assert.rejects(p,/connection ended/);s.dispose();
});
class Element{
 constructor(tag){this.tag=tag;this.children=[];this.nodes=new Map();this.listeners={};this.value='';this.checked=false;}
 querySelector(s){if(!this.nodes.has(s))this.nodes.set(s,new Element());return this.nodes.get(s);}
 append(...v){this.children.push(...v);}replaceChildren(...v){this.children=v;}
 setAttribute(key,value){this.attributes??={};this.attributes[key]=value;}
 focus(){this.focused=true;}
 addEventListener(n,f){this.listeners[n]=f;}showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}remove(){this.removed=true;}
}
function dom(command){const old=globalThis.document,body=new Element();globalThis.document={body,createElement:tag=>new Element(tag)};return {body,link:linkWith(command),restore(){globalThis.document=old;}};}
test('RFID dialog opens passively, writes only after confirmation, retains data and closes after cleanup',async()=>{
 const calls=[];const env=dom(async(_,op,p)=>{calls.push([op,p]);if(op===0x23)return catalogBytes();if(op===0x20)return ticket();if(op===0x21){const b=frame({operation:2});b[3]|=4;b.set([1,2,3,4,5],24);return b;}return Uint8Array.of(0);});
 try{const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector(`[data-${s}]`);await turn();assert.deepEqual(calls.map(c=>c[0]),[0x23]);$('protocol').value='0';$('hex').value='0102030405';$('target').value='0';$('write').onclick();await turn();assert.equal(calls.length,1);$('confirm').checked=true;$('write').onclick();await turn();assert.deepEqual(calls.map(c=>c[0]),[0x23,0x20,0x21]);assert.equal($('confirm').checked,false);assert.match($('detail').textContent,/Readback verified/);$('close').onclick();await done;assert.ok(d.removed);}finally{env.restore();}
});
test('RFID dialog requires an explicit EM4305 write confirmation and clears it after submission',async()=>{
 const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push([op,p]);
  if(op===0x23)return catalogBytes();
  if(op===0x20){assert.deepEqual([...p.slice(0,4)],[1,31,255,1]);return ticket();}
  if(op===0x21)return reportFrame(31,'EM4305  Word 4\nWrite CAFEBABE\nAuthenticated  Yes');
  return Uint8Array.of(0);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector(`[data-${s}]`);
  await turn();$('em4305-word').value='4';$('em4305-password').value='DEADBEEF';$('em4305-data').value='CAFEBABE';
  $('em4305-write').onclick();await turn();assert.equal(calls.length,1);
  assert.match($('status').textContent,/Confirm the authenticated EM4305 write/);
  $('em4305-confirm').checked=true;$('em4305-write').onclick();await turn();
  assert.equal(calls.length,3);assert.equal($('em4305-confirm').checked,false);
  assert.match($('detail').textContent,/Write CAFEBABE/);
  $('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID rejects premature or unsubmitted record data on v1 polls',()=>{
 for(const operation of [0,2,4])for(const stage of [6,8,9]){
  const b=frame({operation,stage,active:stage===6});
  if(stage===9)b[8]=1;
  assert.throws(()=>parseRfidStatus(b,7,catalog),/Inconsistent/);
  if(operation===2&&stage!==8){
   b[3]|=4;
   assert.equal(parseRfidStatus(b,7,catalog).stage,stage);
  }
 }
});
test('RFID displays pending, cancelled and failed writes without leaking diagnostic bytes or repeating',async()=>{
 for(const [stage,submitted,code,record,reason,detail] of [
  [6,true,0x108,true,/Stopping/,/result pending release/],
  [8,true,0,false,/Cancelled/,/Tag unverified/],
  [8,false,0,false,/Cancelled/,/No write submitted/],
  [9,true,0x107,false,/Write timed out/,/Tag unverified/],
  [9,false,0x106,false,/Write unsupported for this target/,/No write submitted/],
  [9,true,0x108,true,/Readback mismatch/,/Tag unverified/],
  [9,true,0x108,false,/error 0x108/,/Tag unverified/],
  [9,false,0x108,true,/Result unknown/,/Tag unverified/],
  [7,false,0,false,/Result unknown/,/Tag unverified/],
  [7,true,0,true,/Readback differs/,/Tag unverified/],
 ]){
  const b=frame({operation:2,stage,active:stage===6,record});
  if(submitted)b[3]|=4;
  new DataView(b.buffer).setInt32(8,code,true);
  if(record)b.set([0xfe,0xed,0x11,0x22,0x33],24);
  let starts=0;
  const env=dom(async(_,op)=>{
   if(op===0x23)return catalogBytes();
   if(op===0x20){starts++;return ticket();}
   if(op===0x21)return b;
   assert.equal(op,0x22);return Uint8Array.of(0);
  });
  try{
   const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
   await turn();$('protocol').value='0';$('hex').value='0102030405';$('target').value='0';
   $('confirm').checked=true;$('write').onclick();await turn();
   if(stage!==6&&(submitted||stage===7||record)){
    assert.match($('status').textContent,/^Tag unverified\. Its contents may have changed\./);
    assert.match($('detail').textContent,reason);
    assert.equal($('feedback').scrollTop,0);
   }else{
    assert.match($('status').textContent,reason);assert.match($('detail').textContent,detail);
   }
   assert.doesNotMatch($('status').textContent+$('detail').textContent,/FEED112233|Readback verified|Keep the tag/i);
   assert.equal($('hex').value,'0102030405');assert.equal($('confirm').checked,false);
   $('close').onclick();await done;assert.equal(starts,1);
  }finally{env.restore();}
 }
});
test('RFID Stop and Close failures keep the write uncertainty warning first, with its reason and controls',async()=>{
 let starts=0,stops=0;
 const env=dom(async(_,op)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){starts++;return ticket();}
  if(op===0x21)throw Error('Status unavailable.');
  if(++stops<3)throw Error('Release still pending.');
  return Uint8Array.of(0);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('protocol').value='0';$('hex').value='0102030405';$('target').value='0';
  $('confirm').checked=true;$('write').onclick();await turn();
  for(const button of ['stop','close']){
   $('feedback').scrollTop=90;
   $(button).onclick();await turn();
   assert.match($('status').textContent,/^Tag unverified.*may have changed.*Use Stop/);
   assert.match($('detail').textContent,/Release still pending.*Result unknown/);
   assert.equal($('feedback').scrollTop,0);assert.ok(!$('stop').disabled&&d.open);
  }
  $('close').onclick();await done;
  assert.equal(stops,3);assert.equal(starts,1);
 }finally{env.restore();}
});
test('RFID keeping a draft after release without final write status still shows an unknown result',async()=>{
 const calls=[];
 const env=dom(async(_,op)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20)return ticket();
  if(op===0x21)throw Error('Status unavailable.');
  assert.equal(op,0x22);return Uint8Array.of(0);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('protocol').value='0';$('hex').value='0102030405';$('hex').oninput();$('target').value='0';
  $('confirm').checked=true;$('write').onclick();await turn();
  $('close').onclick();await turn();
  assert.ok(!$('discard-panel').hidden&&d.open);$('keep').onclick();
  assert.match($('status').textContent,/^Tag unverified.*may have changed/);
  assert.doesNotMatch($('status').textContent,/Use Stop|Operation stopped/);
  assert.equal($('detail').textContent,'Released. Result unknown.');
  assert.ok($('stop').disabled);assert.equal($('hex').value,'0102030405');
  $('close').onclick();$('discard').onclick();await done;
  assert.deepEqual(calls,[0x23,0x20,0x21,0x22]);
 }finally{env.restore();}
});
test('RFID workbench keeps feedback and stop outside scrolling tools and clears the retired editor',async()=>{
 const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20)return ticket();
  if(op===0x21)return reportFrame(11,'Memory plan');
  throw Error('Unexpected request');
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  const [tools,footer]=d.innerHTML.split('<div class="rfid-footer">');
  assert.ok(d.className.includes('rfid-workbench')&&footer);
  assert.equal(tools.match(/<details(?: [^>]*)?>/g).length,10);
  assert.match(tools,/<details data-raw-panel><summary>Signal analysis<\/summary>/);
  assert.match(tools,/<summary>Timer preview<\/summary>/);
  assert.match(tools,/data-preview-drive/);assert.match(tools,/data-preview-ticks/);
  assert.doesNotMatch(tools,/data-(?:status|stop|close)\b/);
  assert.match(footer,/data-feedback.*tabindex="0"/);
  assert.match(footer,/data-stop.*data-close/);
  get('feedback').scrollTop=180;
  get('protocol').value='1';get('protocol').onchange();
  get('hex').value='1234';get('hex').oninput();
  get('name').value='Example.rfid';get('name').oninput();
  get('layout').onclick();await turn();
  assert.equal(get('feedback').scrollTop,0);assert.equal(get('detail').textContent,'Memory plan');
  assert.ok(!get('feedback').hidden&&!get('actions').hidden);
  get('close').onclick();
  assert.ok(get('feedback').hidden&&get('actions').hidden&&!get('discard-panel').hidden);
  get('keep').onclick();
  assert.ok(!get('feedback').hidden&&!get('actions').hidden&&get('discard-panel').hidden);
  assert.equal(get('detail').textContent,'Memory plan');
  get('close').onclick();get('discard').onclick();await done;
  assert.equal(get('hex').value,'');assert.equal(get('name').value,'');
  assert.equal(get('detail').textContent,'');assert.equal(get('file-target').textContent,'');
  assert.deepEqual(calls,[0x23,0x20,0x21]);
 }finally{env.restore();}
});
for(const exit of ['close','disconnect','active'])test('RFID retires once before a delayed dialog event on '+exit,async()=>{
 const calls=[];let release;
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return activityCatalog();
  if(op===0x20)return ticket();
  if(op===0x21){
   const load=frame({operation:4,stage:exit==='active'?1:7,active:exit==='active',record:exit!=='active'});
   assert.deepEqual([...p],[7,0,0,0,9]);
   return fileFrame(briefFrame(load,exit==='active'?'':'Stored format'));
  }
  assert.equal(op,0x22);return new Promise(resolve=>release=resolve);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  let removed=0,finished=0;
  d.close=()=>{d.open=false;};
  d.remove=()=>{removed++;};
  done.then(()=>finished++);
  await turn();
  get('name').value='Example.rfid';get('load').onclick();await turn();
  assert.deepEqual(calls,[0x23,0x20,0x21]);
  if(exit!=='active')assert.ok(get('size').textContent.includes('Stored format')&&get('hex').value);
  if(exit==='disconnect'){
   env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));
  }else get('close').onclick();
  await turn();
  if(exit==='active'){
   assert.deepEqual(calls,[0x23,0x20,0x21,0x22]);
   assert.ok(d.open&&!removed&&!finished);assert.equal(get('name').value,'Example.rfid');
   release(Uint8Array.of(0));await turn();
  }
  assert.equal(d.open,false);assert.equal(removed,1);assert.equal(finished,1);
  assert.equal(get('name').value,'');assert.equal(get('hex').value,'');assert.equal(get('size').textContent,'');
  const nextLink=linkWith(async()=>catalogBytes());
  const next=showRfidNative(nextLink),fresh=env.body.children[1];
  await turn();
  d.listeners.close();get('close').onclick();await turn();
  assert.ok(fresh.open&&!fresh.removed);assert.equal(removed,1);assert.equal(finished,1);
  fresh.querySelector('[data-close]').onclick();await next;
  assert.deepEqual(calls,exit==='active'?[0x23,0x20,0x21,0x22]:[0x23,0x20,0x21]);
 }finally{env.restore();}
});
test('RFID disconnected client clears its private comparison buffer without modifying caller data',async()=>{
 const s=session(async()=>ticket()),data=Uint8Array.of(1,2,3,4,5);
 await s.start({operation:'write',protocol:0,data,target:0,timeout:1000});
 const temporary=s.expected.data;
 assert.notEqual(temporary,data);assert.deepEqual(temporary,data);
 s.link.dispatchEvent(new Event('disconnected'));s.dispose();
 assert.deepEqual(temporary,new Uint8Array(5));assert.deepEqual([...data],[1,2,3,4,5]);
 assert.ok(!s.expected&&!s.canAdjust);await assert.rejects(s.status(),/connection ended/);
});
test('RFID retires its private write copy on refusal, lost admission, cancellation and replacement',async()=>{
 const data=Uint8Array.of(1,2,3,4,5),request={operation:'write',protocol:0,data};
 for(const reason of [1,3,4,'cancel','lost','truncated']){
  const s=session(async(_,op)=>{
   if(op===0x22)return Uint8Array.of(0);
   assert.notEqual(reason,'cancel');
   if(reason==='truncated')return Uint8Array.of(1);
   if(reason==='lost')throw Error('Disconnected');
   throw Object.assign(Error('refused'),{deviceStatus:reason});
  });
  const start=s.start(request),copy=s.expected.data;
  const stop=reason==='cancel'?s.stop():null;
  await assert.rejects(start);await stop;
  assert.equal(s.expected,null);assert.deepEqual(copy,new Uint8Array(5));
  assert.equal(s.attempted,reason==='lost'||reason==='truncated');
  await s.stop();s.dispose();
 }
 const s=session(async(_,op)=>{
  if(op===0x20)return ticket();
  if(op===0x22)return Uint8Array.of(0);
  const b=frame({operation:2});b[3]|=4;b.set(data,24);return b;
 });
 await s.start(request);const copy=s.expected.data;
 await s.stop();assert.deepEqual(copy,data);
 assert.equal((await s.status()).stage,7);
 await assert.rejects(s.start({operation:'invalid'}));assert.deepEqual(copy,data);
 await s.start({operation:'read'});assert.equal(s.expected,null);
 assert.deepEqual(copy,new Uint8Array(5));assert.deepEqual([...data],[1,2,3,4,5]);
 s.dispose();
});
test('RFID dialog Close drains a pending catalog without starting radio',async()=>{
 let release;const env=dom(()=>new Promise(resolve=>release=resolve));
 try{const done=showRfidNative(env.link),d=env.body.children[0];await turn();d.querySelector('[data-close]').onclick();assert.ok(d.open);release(catalogBytes());await done;assert.ok(d.removed);}finally{env.restore();}
});
test('RFID dialog disconnect drains pending start and discards reply across reconnect',async()=>{
 let release;const calls=[];const env=dom(async(_,op)=>{calls.push(op);if(op===0x23)return catalogBytes();return new Promise(resolve=>release=resolve);});
 try{const done=showRfidNative(env.link),d=env.body.children[0];await turn();d.querySelector('[data-protocol]').value='255';d.querySelector('[data-read]').onclick();await turn();env.link.dispatchEvent(new Event('disconnected'));env.link.connected=true;assert.ok(d.open);release(ticket());await done;assert.deepEqual(calls,[0x23,0x20]);}finally{env.restore();}
});
test('RFID rejects inconsistent terminal results and preserves the exact filename',()=>{
 for(const change of [{stage:0},{record:false},{operation:2},{operation:3},{stage:9}]){
  assert.throws(()=>parseRfidStatus(frame(change),7,catalog));
 }
 for(const offset of [8,12]){
  const b=frame();b[offset]=1;
  assert.throws(()=>parseRfidStatus(b,7,catalog));
 }
 const name='\uFEFFá.rfid',page=frame({record:false,operation:5,files:[name]});
 assert.deepEqual(parseRfidStatus(page,7,catalog).files,[name]);
 assert.throws(()=>encodeRfidRequest({operation:'load',name:'\ud800.rfid'},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'toString'},catalog));
});
test('RFID session checks operation and submitted record before reporting a verified result',async()=>{
 let b=frame();
 const s=session(async(_,op)=>op===0x20?ticket():b);
 const data=Uint8Array.of(1,2,3,4,5);
 await s.start({operation:'write',protocol:0,data});data.fill(0);
 await assert.rejects(s.status(),/Unexpected RFID operation/);
 b=frame({operation:2});b[3]|=4;
 await assert.rejects(s.status(),/Readback differs/);
 assert.ok(s.attempted);
 b.set([1,2,3,4,5],24);
 assert.equal((await s.status()).stage,7);
 s.clearComparison();
 await assert.rejects(s.status(),/No submitted record/);
 assert.equal(s.attempted,false);s.dispose();
});
test('RFID concurrent Stop and Close wait for the same cleanup',async()=>{
 let calls=0,release;
 const s=session(async(_,op)=>{
  if(op===0x20)return ticket();
  assert.equal(op,0x22);calls++;return new Promise(resolve=>release=resolve);
 });
 await s.start({operation:'read'});
 const stop=s.stop();await turn();
 const close=s.stop();assert.equal(stop,close);assert.equal(calls,1);
 release(Uint8Array.of(0));await Promise.all([stop,close]);
 assert.equal(calls,1);assert.equal(s.stopping,false);s.dispose();
});
test('RFID save and rename distinguish occupied names from unavailable storage without replay',async()=>{
 const starts=[];let failure=0;
 const env=dom(async(_,op,payload)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){starts.push(payload[1]);return ticket();}
  assert.equal(op,0x21);
  const response=frame({operation:starts.at(-1),stage:9,record:false});
  new DataView(response.buffer).setInt32(8,failure,true);
  return response;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=key=>d.querySelector('[data-'+key+']');
  await turn();get('protocol').value='0';get('hex').value='0102030405';
  get('name').value='Existing.rfid';get('destination').value='Café.rfid';
  for(const action of ['save','rename']){
   for(failure of [0x10d,0x103,-1]){
    get(action).onclick();await turn();
    const status=get('status').textContent;
    assert.match(status,failure===0x10d?/Name already in use.*another filename/:/Check the microSD card/);
    assert.match(status,new RegExp('error 0x'+(failure>>>0).toString(16)));
    assert.equal(get('name').value,'Existing.rfid');assert.equal(get('destination').value,'Café.rfid');
    assert.equal(get('hex').value,'0102030405');assert.equal(get(action).disabled,false);
   }
  }
  assert.deepEqual(starts,[3,3,3,7,7,7]);get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID empty library is withdrawn on a failed refresh and can be retried',async()=>{
 const errors=[0,0x103,0x104,0x108,-1,0];
 const env=dom(async(_,op)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20)return ticket();
  assert.equal(op,0x21);
  const error=errors.shift();
  const reply=frame({operation:5,stage:error?9:7,record:false});
  new DataView(reply.buffer).setInt32(8,error,true);
  return reply;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();
  for(const message of [null,/Check \/sdcard\/rfid/,/Over 4096 entries/,/Invalid RFID file list/,/Check \/sdcard\/rfid/,null]){
   get('list').onclick();await turn();
   const text=get('status').textContent;
   assert.doesNotMatch(text,/pulses/);
   if(message){
    assert.match(text,/Failed/);assert.match(text,message);assert.match(text,/error 0x/);
    assert.equal(get('files').children.length,0);
   }else{
    assert.match(text,/Completed/);assert.match(get('files').children[0].textContent,/No RFID files/);
   }
   assert.equal(get('list').disabled,false);
  }
  assert.equal(errors.length,0);get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID failed next page retains the last confirmed cursor and listing',async()=>{
 const starts=[];let poll=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){starts.push(new TextDecoder().decode(p.subarray(12)));return ticket();}
  assert.equal(op,0x21);poll++;
  if(poll===2||poll===3){
   const failed=frame({stage:9,operation:5,record:false});
   new DataView(failed.buffer).setInt32(8,poll===2?1:0x108,true);return failed;
  }
  const page=frame({operation:5,record:false,files:[poll===1?'A.rfid':'B.rfid']});
  page[23]=1;return page;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();get('list').onclick();await turn();
  for(const message of [/error 0x1/,/Invalid RFID file list/]){
   get('next').onclick();await turn();assert.match(get('status').textContent,message);
   assert.equal(get('prev').disabled,true);assert.equal(get('files').children[0].textContent,'A.rfid');
  }
  get('next').onclick();await turn();assert.equal(get('prev').disabled,false);
  get('prev').onclick();await turn();assert.deepEqual(starts,['','A.rfid','A.rfid','A.rfid','']);
  get('close').onclick();await done;
 }finally{env.restore();}
});

function reportFrame(operation,report){
 const bytes=new TextEncoder().encode(report);
 return Uint8Array.from([...frame({operation,record:false}),bytes.length&255,bytes.length>>8,...bytes]);
}
function rawReportFrame(stage,size=0,offset=0,issue=0,error=0,report=''){
 const header=reportFrame(18,report);
 const b=Uint8Array.from([...header.slice(0,24),...new Uint8Array(9),...header.slice(24)]);
 b[0]=8;b[1]=stage;b[3]=Number(stage<7);b[32]=issue;
 const view=new DataView(b.buffer);
 view.setUint32(8,error,true);view.setUint32(24,size,true);view.setUint32(28,offset,true);
 return b;
}
function pairFrame(part,...args){
 const raw=rawReportFrame(...args);
 const b=Uint8Array.from([...raw.slice(0,33),part,...raw.slice(33)]);
 b[2]=27;
 return b;
}
function pathFrame(paths,more=false){
 const fields=paths.flatMap(path=>path.flatMap(value=>{
  const data=new TextEncoder().encode(value);return [data.length,...data];
 }));
 const b=Uint8Array.from([...frame({operation:20,record:false}),...fields]);
 b[22]=paths.length;b[23]=Number(more);return b;
}
function favoriteFrame(paths,{action=0,position=0,total=paths.length}={}){
 const b=pathFrame(paths,total>position-position%4+4);b[2]=23;
 return Uint8Array.of(...b.slice(0,24),action,position,total,...b.slice(24));
}
test('RFID favorites bind actions and page positions to the requested file and reject impossible pages',()=>{
 const request={operation:'favorites',folder:'Box',name:'A.RAW',favorite:{action:'pin'}};
 const b=encodeRfidRequest(request,catalog);
 assert.deepEqual([...b.slice(0,14)],[2,23,255,0,0,0,0,0,2,5,3,0,1,0]);
 assert.equal(new TextDecoder().decode(b.slice(14)),'A.RAWBox');
 const list={operation:'favorites',favorite:{action:'list',page:7}};
 assert.deepEqual([...encodeRfidRequest(list,catalog).slice(8)],[2,0,0,0,0,7]);
 for(const bad of [{action:'list',page:8},{action:'list',page:-1},{action:'list',page:0.5},
                   {action:'x'},{action:'pin'},undefined,null])
  assert.throws(()=>encodeRfidRequest({...list,favorite:bad},catalog));
 for(const extra of [{name:'a.txt'},{folder:'Assets'},{folder:'a/.b'},{name:'A/B.rfid'},
     {favorite:{action:'list'}},{favorite:{action:'up',page:1}},{protocol:0},{target:1},{timeout:1},
     {destination:'A'},{data:Uint8Array.of(0)},{operation:'fileInfo'}])
  assert.throws(()=>encodeRfidRequest({...request,...extra},catalog));
 const parse=(bytes,ctx={})=>parseRfidStatus(bytes,7,catalog,{...request,entry:request.name,...ctx});
 const paths=[['Box','A.raw'],['','A.raw'],['Café','A.raw'],['Lab','B.rfid']];
 const reply=favoriteFrame(paths,{action:1,total:5});
 assert.deepEqual(parse(reply).favorite,{action:'pin',position:0,total:5});
 for(let i=0;i<reply.length;i++)assert.throws(()=>parse(reply.slice(0,i)));
 for(const [offset,value] of [[1,1],[3,2],[16,1],[20,1],[21,1],[22,3],[23,0],[24,2],
                               [25,1],[25,5],[26,0],[26,33],[27,64],[28,47]]){
  const bad=reply.slice();bad[offset]=value;
  assert.throws(()=>parse(bad),'offset '+offset);
 }
 assert.throws(()=>parse(favoriteFrame([paths[0],['box','A.RAW']],{action:1})));
 const upper=['CAFÉ','ÄÅÆÇÉÑÖÜΣΦ.RAW'],lower=['Café','äåæçéñöüσφ.raw'];
 assert.deepEqual(parse(favoriteFrame([lower],{action:1}),{folder:upper[0],entry:upper[1]}).paths,
  [{folder:lower[0],name:lower[1]}]);
 assert.throws(()=>parse(favoriteFrame([paths[0],lower,upper],{action:1})));
 assert.throws(()=>encodeRfidRequest({operation:'move',name:'A.raw',folder:'CAFÉ',destination:'Café'},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'rawRename',name:upper[1],destination:lower[1]},catalog));
 assert.throws(()=>parse(favoriteFrame([paths[0],['ASSETS','B.rfid']],{action:1})));
 assert.throws(()=>parse(favoriteFrame([paths[0]],{action:2}),{favorite:{action:'unpin'}}));
 for(const action of ['up','down']){
  const b=favoriteFrame([paths[0]],{action:action==='up'?3:4});
  assert.throws(()=>parse(b,{favorite:{action}}));
 }
 const page={folder:'',entry:'',favorite:{action:'list',page:1}};
 assert.throws(()=>parse(favoriteFrame(paths),page));
 assert.equal(parse(favoriteFrame([paths[0]],{position:4,total:5}),page).paths.length,1);
 const pending=frame({operation:23,stage:1,active:true,record:false});
 assert.equal(parse(pending).favorite,undefined);
 assert.throws(()=>parse(Uint8Array.of(...pending,0,0,0)));
 const blank=favoriteFrame([],{action:2});
 assert.equal(parse(blank,{favorite:{action:'unpin'}}).favorite.total,0);
});
test('RFID favorite rows follow reordering across pages, errors, cancellation and lost acknowledgements',async()=>{
 const entries=[['','A.raw'],['Lab','B.rfid'],['Café','C.rfid'],['D','D.raw']];
 let action,page,operation,name,folder,fail=0,pending=false,stopped=false,lost=false;
 const starts=[],env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   operation=p[1];action=p[12];page=p[13];
   name=new TextDecoder().decode(p.slice(12+p[8],12+p[8]+p[9]));
   folder=new TextDecoder().decode(p.slice(12+p[8]+p[9]));
   starts.push([operation,action,page,folder,name]);
   if(lost)throw Error('lost');return ticket();
  }
  if(op===0x22){pending=false;stopped=true;return Uint8Array.of(0);}
  if(operation===17)return frame({operation,record:false,files:['E.raw']});
  if(operation===19)return reportFrame(19,'Size  10 bytes');
  if(fail||pending||stopped){
   const b=frame({operation,record:false,stage:pending?1:stopped?8:9,active:pending});
   new DataView(b.buffer).setInt32(8,fail,true);stopped=false;return b;
  }
  assert.equal(operation,23);
  let position=page*4;
  if(action){
   if(action===1)entries.push([folder,name]);
   position=entries.findIndex(([f,n])=>f===folder&&n===name);
   if(action===2){
    entries.splice(position,1);position=Math.max(0,Math.min(entries.length-1,position));
   }else if(action>2){
    const target=position+(action===3?-1:1);
    [entries[target],entries[position]]=[entries[position],entries[target]];position=target;
   }
  }
  const start=position-position%4;
  return favoriteFrame(entries.slice(start,start+4),{action,position,total:entries.length});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get(k).onclick();await turn();};
  const row=i=>get('favorite-files').children[i];
  const select=a=>{get('favorite-action').value=a;get('favorite-action').onchange();};
  await turn();get('hex').value='FE';get('hex').oninput();
  await click('favorites');assert.equal(row(1).textContent,'2 · Lab/B.rfid');
  assert.ok(get('favorite-next').disabled&&get('favorite-prev').disabled);
  select('up');assert.ok(row(0).disabled);
  select('down');assert.ok(row(3).disabled);const stale=row(1);
  await click('raw-list');get('raw-action').value='pin';get('raw-files').children[0].onclick();await turn();
  assert.deepEqual(starts.at(-1),[23,1,0,'','E.raw']);assert.equal(row(0).textContent,'5 · E.raw');
  assert.ok(get('favorite-panel').open&&row(0).focused&&!get('favorite-prev').disabled);
  stale.onclick();await turn();assert.equal(starts.length,3);
  select('up');row(0).onclick();await turn();assert.equal(row(3).textContent,'4 · E.raw');
  assert.ok(row(3).focused&&!get('favorite-next').disabled);
  select('down');row(3).onclick();await turn();assert.equal(row(0).textContent,'5 · E.raw');
  await click('favorite-prev');assert.deepEqual(starts.at(-1),[23,0,0,'','']);
  await click('favorite-next');assert.deepEqual(starts.at(-1),[23,0,1,'','']);
  select('unpin');row(0).onclick();await turn();assert.equal(row(3).textContent,'4 · D/D.raw');
  assert.equal(get('favorite-action').value,'fileInfo');row(1).onclick();await turn();
  assert.match(get('detail').textContent,/Lab\/B\.rfid/);assert.equal(get('hex').value,'FE');
  const keep=row(0);
  for(const [code,reason] of [[0x104,/full \(32\).*limit \(4096\)/],[0x105,/not found/],[0x101,/memory/],[0x10d,/edge/],[1,/microSD/]]){
   fail=code;await click('favorites');assert.equal(row(0),keep);assert.match(get('status').textContent,reason);
  }
  fail=0;pending=true;await click('favorites');assert.ok(get('favorite-action').disabled&&row(0).disabled);
  await click('stop');assert.equal(row(0),keep);assert.match(get('status').textContent,/Cancelled/);
  lost=true;select('unpin');row(0).onclick();await turn();
  assert.match(get('detail').textContent,/unconfirmed/);assert.equal(row(0),undefined);
  const n=starts.length;keep.onclick();await click('stop');assert.equal(starts.length,n);
  env.link.dispatchEvent(new Event('disconnected'));await done;assert.equal(get('favorite-label').textContent,'');
 }finally{env.restore();}
});
test('RFID folder operations require explicit scoped names, a different destination and empty results',()=>{
 const create={operation:'createFolder',folder:'Box/Café'},move={operation:'move',name:'Box.raw',folder:'A',destination:'Box'};
 assert.deepEqual([...encodeRfidRequest(create,catalog).slice(0,12)],[2,21,255,0,0,0,0,0,0,0,9,0]);
 const payload=encodeRfidRequest(move,catalog);
 assert.deepEqual([...payload.slice(0,12)],[2,22,255,0,0,0,0,0,3,7,1,0]);
 assert.equal(new TextDecoder().decode(payload.slice(12)),'BoxBox.rawA');
 assert.equal(encodeRfidRequest({...move,destination:''},catalog)[8],0);
 assert.equal(encodeRfidRequest({...move,folder:'A'.repeat(63),name:'A'.repeat(58)+'.rfid',
    destination:'B'.repeat(63)},catalog).length,201);
 for(const extra of [{folder:''},{folder:undefined},{name:'A.raw'},{destination:'Box'}])
  assert.throws(()=>encodeRfidRequest({...create,...extra},catalog));
 for(const extra of [{name:''},{name:'A.txt'},{name:'A/B.raw'},{destination:'a'},{destination:'assets'},
                     {destination:'/'},{destination:undefined},{destination:null},{destination:'A//B'}])
  assert.throws(()=>encodeRfidRequest({...move,...extra},catalog));
 for(const request of [create,move]){
  for(const extra of [{timeout:3},{target:1},{protocol:0},{data:Uint8Array.of(3)},{folder:'A/AsSeTs'},
                      {folder:'../here'},{folder:'Q'.repeat(64)},{folder:'/root'},{folder:'A/'}])
   assert.throws(()=>encodeRfidRequest({...request,...extra},catalog));
  const operation=request===move?22:21,b=frame({operation,record:false});
  assert.equal(parseRfidStatus(b,7,catalog).operation,operation);
  for(let i=16;i<24;i++){
   const bad=b.slice();bad[i]=1;assert.throws(()=>parseRfidStatus(bad,7,catalog));
  }
  assert.throws(()=>parseRfidStatus(Uint8Array.from([...b,0]),7,catalog));
 }
});
test('RFID folder creation and file moves use checked paths, clear old rows and retain editor text',async()=>{
 let req,error=0,pending=false,stopped=false,lost=false;
 const calls=[],env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   const part=(offset,size)=>new TextDecoder().decode(p.slice(offset,offset+size));
   req=[p[1],part(12,p[8]),part(12+p[8],p[9]),part(12+p[8]+p[9],p[10])];
   calls.push(req);if(lost)throw Error('timeout');return ticket();
  }
  if(op===0x22){stopped=true;pending=false;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  const [operation]=req;
  if(operation===5||operation===17)return frame({operation,record:false,files:[operation===5?'Demo.rfid':'A.raw']});
  if(operation===20)return pathFrame([['Lab/Café','Test.raw']]);
  const result=frame({operation,record:false,stage:pending?1:stopped?8:error?9:7,active:pending});
  new DataView(result.buffer).setInt32(8,error,true);return result;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get(k).onclick();await turn();};
  await turn();get('name').value='Draft.rfid';get('hex').value='A';get('hex').oninput();
  get('new-folder').value='Box/Items';await click('mkdir');
  assert.deepEqual(req,[21,'','','Box/Items']);assert.match(get('detail').textContent,/Created .*Box\/Items/);
  await click('list');await click('raw-list');get('query').value='Test';await click('search');
  for(const [selector,list,value] of [['file','files','Demo.rfid'],['raw','raw-files','A.raw'],['match','matches','Lab/Café/Test.raw']]){
   get(selector+'-action').value='move';get(list).children[0].onclick();await turn();
   assert.ok(get('organize').open&&get('move-folder').focused);
   assert.equal(get('move-source').value,value);assert.equal(get('move-confirm').checked,false);
  }
  const stale=get('matches').children[0];
  get('move-confirm').checked=true;get('move-folder').oninput();
  await click('move');assert.match(get('status').textContent,/Confirm moving/);
  get('move-confirm').checked=true;await click('move');assert.match(get('status').textContent,/destination folder/);
  get('move-folder').value='/';get('move-source').value='/A.raw';get('move-confirm').checked=true;
  await click('move');assert.match(get('status').textContent,/relative/);assert.equal(calls.length,4);
  stale.onclick();get('move-folder').value='Box';
  for(const [code,reason] of [[0x10d,/already exists/],[0x105,/Missing source/],[0x108,/favorites index/],[1,/microSD/]]){
   error=code;get('move-confirm').checked=true;await click('move');
   assert.deepEqual(req,[22,'Box','Test.raw','Lab/Café']);assert.match(get('status').textContent,reason);
   assert.equal(get('move-confirm').checked,false);assert.equal(get('matches').children[0],stale);
  }
  error=0;get('move-folder').value='/';get('move-confirm').checked=true;await click('move');
  assert.deepEqual(req,[22,'','Test.raw','Lab/Café']);assert.match(get('detail').textContent,/Moved to \/sdcard\/rfid\/Test.raw/);
  for(const k of ['matches','files','raw-files'])assert.equal(get(k).children.length,0);
  stale.onclick();assert.equal(get('move-source').value,'');assert.equal(get('hex').value,'A');
  pending=true;get('new-folder').value='Box';await click('mkdir');
  assert.ok(get('move').disabled&&get('new-folder').disabled);
  await click('stop');assert.match(get('status').textContent,/Cancelled/);
  lost=true;await click('mkdir');assert.match(get('detail').textContent,/unconfirmed/);assert.ok(get('mkdir').disabled);
  const n=calls.length;await click('mkdir');await click('stop');assert.equal(calls.length,n);
  get('move-source').value='Demo.rfid';get('move-confirm').checked=true;
  env.link.dispatchEvent(new Event('disconnected'));await done;
  assert.equal(get('move-source').value,'');assert.equal(get('move-confirm').checked,false);
 }finally{env.restore();}
});
test('RFID archive changes require scoped RAW filenames, empty result fields and a matching operation',async()=>{
 const rename={operation:'rawRename',name:'A.RAW',destination:'B.raw',folder:'Lab/Č'};
 const remove={operation:'rawDelete',name:'X.raw'};
 for(const [cmd,code] of [[rename,24],[remove,25]]){
  const b=encodeRfidRequest(cmd,catalog);
  assert.deepEqual([...b.slice(0,12)],[2,code,255,0,0,0,0,0,code===24?5:0,5,code===24?6:0,0]);
  assert.equal(new TextDecoder().decode(b.slice(12)),code===24?'B.rawA.RAWLab/Č':'X.raw');
  for(const invalid of [{timeout:100},{protocol:0},{target:1},{folder:'../Lib'},{folder:'Box/ASSETS'},
    {name:'A.rfid'},{name:undefined},{name:'.raw'},{name:' X.raw'},{name:'d/A.raw'},{data:Uint8Array.of(1)},
    {destination:'File.rfid'},{destination:'a.raw'},{destination:'a/'.repeat(20)+'B.raw'}]){
   assert.throws(()=>encodeRfidRequest({...cmd,...invalid},catalog));
  }
  const ok=frame({operation:code,record:false});
  assert.equal(parseRfidStatus(ok,7,catalog).operation,code);
  for(let i=16;i<24;i++){
   const invalid=ok.slice();invalid[i]=1;assert.throws(()=>parseRfidStatus(invalid,7,catalog));
  }
  assert.throws(()=>parseRfidStatus(Uint8Array.of(...ok,0),7,catalog));
  assert.throws(()=>parseRfidStatus(frame({operation:code}),7,catalog));
  const wrong=session(async(_,op)=>op===0x20?ticket():frame({operation:code===24?25:24,record:false}));
  await wrong.start(cmd);await assert.rejects(wrong.status(),/Unexpected RFID operation/);wrong.dispose();
  for(const deviceStatus of [3,4]){
   let count=0;
   const s=session(async()=>{count++;throw Object.assign(Error('refused'),{deviceStatus});});
   await assert.rejects(s.start(cmd),/RAW file change unavailable/);
   assert.equal(count,1);assert.ok(!s.attempted);s.dispose();
  }
 }
 const max='x'.repeat(59)+'.raw';
 assert.equal(encodeRfidRequest({...rename,name:max,destination:'y'+max.slice(1),folder:'L'.repeat(63)},catalog).length,201);
 assert.throws(()=>encodeRfidRequest({...rename,destination:'y'+max},catalog));
});
test('RFID review binds the selected path, defaults to cancellation and never repeats an uncertain file change',async()=>{
 let req,error=0,lost=false;
 const calls=[],env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   const part=(offset,size)=>new TextDecoder().decode(p.slice(offset,offset+size));
   req=[p[0],p[1],part(12,p[8]),part(12+p[8],p[9]),part(12+p[8]+p[9],p[10])];
   calls.push(req);if(lost)throw Error('timeout');return ticket();
  }
  if(op===0x22)return Uint8Array.of(0);
  assert.equal(op,0x21);
  const [,operation]=req;
  if(operation===5||operation===17)return frame({operation,record:false,files:[operation===5?'Old.rfid':'Bad.raw']});
  if(operation===20)return pathFrame([['Lab/Café','Old.raw'],['Lab/Café','Old.rfid']]);
  if(operation===23)return favoriteFrame([['Box','Old.rfid']]);
  const result=frame({operation,record:false,stage:error?9:7});
  new DataView(result.buffer).setInt32(8,error,true);return result;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get(k).onclick();await turn();};
  const confirm=get('review-confirm'),apply=get('review-apply'),next=get('review-next');
  await turn();get('name').value='Draft.rfid';get('hex').value='A';get('query').value='Old';
  await click('list');await click('raw-list');await click('favorites');await click('search');
  const stale=get('matches').children[0];
  get('match-action').value='rename';stale.onclick();
  assert.ok(get('organize').open&&next.focused&&!get('review-panel').hidden);
  assert.equal(next.value,'Old.raw');assert.equal(get('review-path').textContent,'/sdcard/rfid/Lab/Café/Old.raw');
  await click('review-apply');assert.match(get('status').textContent,/Confirm the file change/);
  confirm.checked=true;next.value='OLD.raw';next.oninput();assert.equal(confirm.checked,false);
  confirm.checked=true;await click('review-apply');assert.match(get('status').textContent,/different filename/);
  next.value='wrong.rfid';confirm.checked=true;await click('review-apply');
  assert.match(get('status').textContent,/direct .raw/);assert.ok(!get('review-panel').hidden&&!confirm.checked);
  assert.equal(next.value,'wrong.rfid');
  confirm.checked=true;await click('review-cancel');assert.ok(!confirm.checked&&get('review-panel').hidden);
  assert.equal(next.value,'');assert.equal(get('review-path').textContent,'');assert.equal(calls.length,4);
  for(const [code,reason] of [[0x10d,/already exists/],[0x105,/not found/],[0x108,/favorites index/]]){
   error=code;stale.onclick();next.value='New.raw';confirm.checked=true;await click('review-apply');
   assert.deepEqual(req,[2,24,'New.raw','Old.raw','Lab/Café']);assert.match(get('status').textContent,reason);
   assert.ok(!confirm.checked&&apply.disabled);assert.equal(get('matches').children[0],stale);
  }
  error=0;stale.onclick();next.value='New.raw';confirm.checked=true;
  apply.onclick();apply.onclick();await turn();assert.equal(calls.length,8);
  assert.match(get('detail').textContent,/Renamed to .*Lab\/Café\/New.raw/);
  for(const k of ['matches','files','raw-files','favorite-files'])assert.equal(get(k).children.length,0);
  stale.onclick();assert.equal(get('review-panel').hidden,true);
  assert.equal(get('name').value,'Draft.rfid');assert.equal(get('hex').value,'A');
  await click('raw-list');get('raw-action').value='delete';get('raw-files').children[0].onclick();
  assert.ok(get('review-rename').hidden&&get('review-cancel').focused&&!confirm.checked);
  confirm.checked=true;await click('review-apply');assert.deepEqual(req,[2,25,'','Bad.raw','']);
  assert.match(get('detail').textContent,/Deleted .*Bad.raw/);
  await click('favorites');get('favorite-action').value='rename';get('favorite-files').children[0].onclick();
  next.value='Next.rfid';confirm.checked=true;error=0x108;await click('review-apply');
  assert.match(get('status').textContent,/favorites index/);
  get('favorite-files').children[0].onclick();error=0;
  next.value='Next.rfid';confirm.checked=true;await click('review-apply');
  assert.deepEqual(req,[2,7,'Next.rfid','Old.rfid','Box']);
  await click('list');get('file-action').value='delete';get('files').children[0].onclick();
  assert.equal(get('review-path').textContent,'/sdcard/rfid/Old.rfid');
  lost=true;confirm.checked=true;await click('review-apply');assert.deepEqual(req,[1,6,'','Old.rfid','']);
  assert.match(get('detail').textContent,/unconfirmed/);assert.equal(get('files').children.length,0);
  const count=calls.length;await click('review-apply');await click('stop');assert.equal(calls.length,count);
  env.link.dispatchEvent(new Event('disconnected'));await done;
  assert.equal(get('review-path').textContent,'');assert.ok(!confirm.checked);
 }finally{env.restore();}
});
test('RFID review keeps a root selection independent of an open record subfolder',async()=>{
 let op,start;
 const env=dom(async(_,code,bytes)=>{
  if(code===0x23)return activityCatalog();
  if(code===0x20){op=bytes[1];start=bytes;return ticket();}
  if(op===5){
   const nested=start[10]>0;
   const b=frame({operation:op,record:false,files:[nested?'Old.rfid':'Box']});
   b[20]=+!nested;return b;
  }
  if(op===20)return pathFrame([['','Old.rfid']]);
  return frame({operation:op,record:false});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('list').onclick();await turn();get('files').children[0].onclick();await turn();
  assert.match(get('folder').textContent,/Box/);get('query').value='Old';get('search').onclick();await turn();
  get('match-action').value='rename';get('matches').children[0].onclick();
  get('review-next').value='First.rfid';get('review-confirm').checked=true;get('review-apply').onclick();await turn();
  assert.equal(op,7);assert.equal(start[0],1);assert.equal(start[10],0);
  assert.equal(new TextDecoder().decode(start.slice(12)),'First.rfidOld.rfid');
  assert.equal(get('detail').textContent,'Renamed to /sdcard/rfid/First.rfid');
  get('close').onclick();await done;
 }finally{env.restore();}
});
for(const stopMode of ['late','failure','close'])test('RFID reviewed delete handles '+stopMode+' release without duplicate submission',async()=>{
 let op,changes=0,stops=0;
 const env=dom(async(_,code,p)=>{
  if(code===0x23)return catalogBytes();
  if(code===0x20){op=p[1];if(op===25)changes++;return ticket();}
  if(code===0x22){
   assert.deepEqual(p,ticket());stops++;
   if(stopMode==='failure'&&stops===1)throw Error('Release lost.');
   return Uint8Array.of(0);
  }
  if(op===17)return frame({operation:op,record:false,files:['Test.raw']});
  assert.equal(op,25);
  return frame({operation:op,record:false,stage:stops?7:1,active:!stops});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='0';get('hex').value='AB';get('hex').oninput();
  get('raw-list').onclick();await turn();get('raw-action').value='delete';
  get('raw-files').children[0].onclick();get('review-confirm').checked=true;get('review-apply').onclick();await turn();
  assert.equal(changes,1);assert.equal(get('review-panel').hidden,true);
  assert.equal(get('review-apply').disabled,true);assert.equal(get('stop').disabled,false);
  get(stopMode==='close'?'close':'stop').onclick();await turn();
  if(stopMode==='failure'){
   assert.match(get('detail').textContent,/File change unconfirmed/);assert.ok(!get('stop').disabled);
   get('stop').onclick();await turn();
  }
  if(stopMode==='close'){
   assert.ok(!get('discard-panel').hidden);get('keep').onclick();
   assert.match(get('detail').textContent,/File change unconfirmed/);
  }else assert.match(get('detail').textContent,/Deleted .*Test.raw/);
  assert.equal(get('raw-files').children.length,0);assert.equal(changes,1);assert.equal(get('hex').value,'AB');
  env.link.dispatchEvent(new Event('disconnected'));await done;
 }finally{env.restore();}
});
test('RFID search binds all returned paths to the exact text and cursor',()=>{
 const req={operation:'search',query:'tEst'};
 const b=encodeRfidRequest({...req,name:'Test.raw',folder:'Café'},catalog);
 assert.deepEqual([...b.slice(0,12)],[2,20,255,0,0,0,0,0,4,8,5,0]);
 assert.equal(new TextDecoder().decode(b.slice(12)),'tEstTest.rawCafé');
 for(const bad of [{folder:'A'},{name:'nomatch.raw'},{folder:'X/assets',name:'Test.raw'},
   {name:'Other/Test.raw'},{query:''},{query:'x'.repeat(64)},{query:'/'},{query:'*'},
   {query:'\x7f'},{query:'\ud800'},{query:'É',name:'é.rfid'},{timeout:1},{target:1},
   {destination:'Test.raw'},{data:Uint8Array.of(1)},{protocol:0}])
  assert.throws(()=>encodeRfidRequest({...req,...bad},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'list',query:'x'},catalog));
 const paths=[['','Test.raw'],['A','Test.Rfid'],['A/Café','ABCtest.rfid'],['Z','test.raw']];
 const valid=pathFrame(paths,true);
 const parse=(bytes,extra)=>parseRfidStatus(bytes,7,catalog,{query:'tEst',entry:'',folder:'',...extra});
 assert.deepEqual(parse(valid).paths,paths.map(([folder,name])=>({folder,name})));
 assert.deepEqual(parse(pathFrame([])).paths,[]);
 for(let i=0;i<valid.length;i++)assert.throws(()=>parse(valid.slice(0,i)));
 for(const i of [1,3,16,20,21,22,23,24,25]){
  const bad=valid.slice();bad[i]=i===1?2:i===23?2:i>=22?64:1;assert.throws(()=>parse(bad));
 }
 assert.throws(()=>parse(valid,{query:'other'}));
 assert.throws(()=>parse(valid,{entry:'Test.raw'}));
 assert.throws(()=>parse(pathFrame(paths.slice(0,2),true)));
 assert.throws(()=>parse(pathFrame(paths.toReversed())));
 for(const item of [['assets','Test.raw'],['a/.b','Test.rfid'],['a','Test.txt'],['a','wrong.raw'],
   ['Folder','Test.raw/'],['A'.repeat(64),'Test.raw'],['A','Test'+'a'.repeat(56)+'.raw']])
  assert.throws(()=>parse(pathFrame([item])));
 const longest=Array.from('ABCD',ch=>[ch.repeat(63),'Test'+'X'.repeat(54)+'.rfid']);
 const frameMax=pathFrame(longest,true);
 assert.equal(frameMax.length,536);assert.equal(parse(frameMax).paths.length,4);
});
test('RFID archive search binds the selected root, reserved components and cursor to the request',async()=>{
 const req={operation:'search',archive:true,query:'Test',folder:'Café',name:'Test.raw'};
 const payload=encodeRfidRequest(req,[]);
 assert.deepEqual([...payload.slice(0,12)],[3,20,255,0,0,0,0,0,4,8,5,1]);
 assert.equal(new TextDecoder().decode(payload.slice(12)),'TestTest.rawCafé');
 assert.throws(()=>encodeRfidRequest({...req,folder:'A/ASSETS'},[]));
 const page=pathFrame([['Z/ASSETS','Test.raw']]);
 const context={query:'Test',folder:'Café',entry:'Test.raw',archive:true};
 assert.throws(()=>parseRfidStatus(page,7,[],context),/Reserved/);
 assert.throws(()=>parseRfidStatus(pathFrame([]),7,[],{...context,folder:'A/AsSeTs'}),/Reserved/);
 assert.throws(()=>parseRfidStatus(frame({operation:5,record:false}),7,[],context),/archive/);
 const session=new RfidSession(linkWith(async(_,op)=>op===0x20?ticket():page));
 const active=session.start(req);req.archive=false;await active;
 await assert.rejects(session.status(),/Reserved/);session.dispose();assert.equal(session.archive,false);
});
for(const modern of [true,false])test('RFID archive browsing keeps inspection, diagnostics and history scoped, extended poll '+modern,async()=>{
 const calls=[],rows=[['','Test.raw'],['A','Test.Rfid'],['A/Café','Test.rfid'],['Z','test.raw']];
 let error=0,busy=false,request,pending=false,cancelled=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return modern?activityCatalog():catalogBytes();
  if(op===0x20){
   const part=(offset,size)=>new TextDecoder().decode(p.slice(offset,offset+size));
   request=[p[0],p[11],p[1],part(12,p[8]),part(12+p[8],p[9]),part(12+p[8]+p[9],p[10])];
   calls.push(request);
   if(busy)throw Object.assign(Error('busy'),{deviceStatus:1});
   return ticket();
  }
  if(op===0x22){pending=false;cancelled=true;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  const [,,operation,query,name]=request;
  if(operation===19)return reportFrame(19,'Size  81 bytes');
  if(operation===18){
   assert.deepEqual([...p],modern?[7,0,0,0,8]:[7,0,0,0]);
   if(modern)return rawReportFrame(9,3,3,1,0x108);
   const b=reportFrame(18,'');b[1]=9;new DataView(b.buffer).setInt32(8,0x108,true);return b;
  }
  assert.equal(operation,20);
  if(cancelled){cancelled=false;return frame({operation,record:false,stage:8});}
  if(pending)return frame({operation,record:false,stage:1,active:true});
  if(error){
   const b=frame({operation,record:false,stage:9});
   new DataView(b.buffer).setInt32(8,error,true);return b;
  }
  if(query==='Missing')return pathFrame([]);
  return name?pathFrame([['ZZ','Test.raw']]):pathFrame(rows,true);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get(k).onclick();await turn();};
  const row=i=>get('matches').children[i];
  await turn();get('name').value='Draft.rfid';get('hex').value='A';get('hex').oninput();
  get('match-action').value='delete';get('archive-action').value='fileInfo';
  await click('archive');assert.deepEqual(request,[3,1,20,'.','','']);
  assert.match(get('match-label').textContent,/lfrfid\/ · All files · Page 1/);
  assert.ok(get('library-options').hidden&&get('match-action').disabled&&!get('archive-options').hidden);
  assert.match(get('status').textContent,/4 matches on this page/);
  const first=row(0);
  get('query').value='Test';await click('search-next');
  assert.match(get('status').textContent,/1 match on this page/);
  assert.deepEqual(request,[3,1,20,'.','test.raw','Z']);
  first.onclick();await turn();assert.equal(calls.length,2);
  busy=true;await click('search');busy=false;
  assert.match(get('status').textContent,/busy/);assert.match(get('match-label').textContent,/Page 2/);
  assert.ok(get('library-options').hidden);await click('search-prev');
  assert.deepEqual(request,[3,1,20,'.','','']);row(2).onclick();await turn();
  assert.deepEqual(request,[3,1,19,'','Test.rfid','A/Café']);
  assert.match(get('detail').textContent,/\/sdcard\/lfrfid\/A\/Café\/Test\.rfid/);
  const before=calls.length;
  get('archive-action').value='delete';row(1).onclick();await turn();assert.equal(calls.length,before);
  get('archive-action').value='rawAnalyze';get('archive-action').onchange();
  assert.ok(row(1).disabled&&!row(3).disabled);row(3).onclick();await turn();
  assert.deepEqual(request,[3,1,18,'','test.raw','Z']);
  assert.equal(get('detail').textContent,'/sdcard/lfrfid/Z/test.raw');
  await click('inspect-failure');assert.deepEqual(request,[3,1,19,'','test.raw','Z']);
  error=0x105;await click('archive');assert.match(get('status').textContent,/Archive not found/);
  error=0x104;await click('archive');assert.match(get('status').textContent,/4096 entries in the archive/);
  error=0;pending=true;await click('archive');assert.ok(get('archive').disabled&&row(0).disabled);
  await click('stop');assert.match(get('status').textContent,/Cancelled/);
  assert.ok(!get('archive-options').hidden);get('query').value='Missing';await click('archive');
  assert.deepEqual(request,[3,1,20,'Missing','','']);assert.match(row(0).textContent,/No matching files/);
  get('query').value='Test';await click('archive');const stale=row(2);
  await click('search');assert.deepEqual(request,[2,0,20,'Test','','']);
  assert.ok(get('archive-options').hidden&&!get('library-options').hidden);
  assert.equal(get('match-action').value,'fileInfo');
  const count=calls.length;stale.onclick();await turn();assert.equal(calls.length,count);
  row(2).onclick();await turn();assert.deepEqual(request,[2,0,19,'','Test.rfid','A/Café']);
  assert.match(get('detail').textContent,/\/sdcard\/rfid\/A\/Café\/Test\.rfid/);
  assert.equal(get('name').value,'Draft.rfid');assert.equal(get('hex').value,'A');
  await click('close');await click('discard');await done;
  assert.equal(get('matches').children.length,0);
 }finally{env.restore();}
});
test('RFID recursive search preserves draft, cursors and results during navigation, refusal and cancel',async()=>{
 let req,fail=0,pending=false,stopCount=0,cancelled=false;
 const calls=[],rows=[['','Test.raw'],['A','Test.Rfid'],['A/Café','Test.rfid'],['Z','test.raw']];
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   const part=(offset,size)=>new TextDecoder().decode(p.slice(offset,offset+size));
   req=[p[1],part(12,p[8]),part(12+p[8],p[9]),part(12+p[8]+p[9],p[10])];
   calls.push(req);return ticket();
  }
  if(op===0x22){stopCount++;pending=false;cancelled=stopCount===1;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  const [operation,query,name]=req;
  if(cancelled){cancelled=false;return frame({operation,record:false,stage:8});}
  if(operation===19)return reportFrame(19,'Size  32 bytes');
  if(operation===18)return reportFrame(18,'Pairs  10');
  if(operation===16)return Uint8Array.from([...frame({operation,record:false,files:[name]}).slice(0,24),
    0,0,0,...frame({operation,record:false,files:[name]}).slice(24)]);
  if(operation===5)return frame({operation,record:false});
  if(fail||pending){
   const b=frame({operation,record:false,stage:pending?1:9,active:pending});
   new DataView(b.buffer).setInt32(8,fail,true);return b;
  }
  if(query==='Empty')return pathFrame([]);
  return name?pathFrame([['ZZ','Test.raw']]):pathFrame(rows,true);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get(k).onclick();await turn();};
  const row=i=>get('matches').children[i];
  await turn();get('name').value='Draft.rfid';get('hex').value='A';get('hex').oninput();
  get('query').value='Test';await click('search');
  const stale=row(0);assert.equal(row(2).textContent,'A/Café/Test.rfid');
  assert.equal(get('search-next').disabled,false);assert.equal(get('search-prev').disabled,true);
  get('query').value='Empty';await click('search-next');
  assert.deepEqual(req,[20,'Test','test.raw','Z']);assert.equal(row(0).textContent,'ZZ/Test.raw');
  stale.onclick();await turn();assert.equal(calls.length,2);assert.ok(get('search-next').disabled);
  fail=0x104;await click('search-prev');assert.match(get('status').textContent,/4096/);
  assert.equal(row(0).textContent,'ZZ/Test.raw');fail=0;
  await click('search-prev');assert.deepEqual(req,[20,'Test','','']);
  row(2).onclick();await turn();assert.deepEqual(req,[19,'','Test.rfid','A/Café']);
  assert.match(get('detail').textContent,/A\/Café\/Test\.rfid/);
  get('match-action').value='rawAnalyze';get('match-action').onchange();
  assert.ok(row(2).disabled);row(0).onclick();await turn();
  assert.deepEqual(req,[18,'','Test.raw','']);
  get('file-action').value='delete';
  get('match-action').value='open';get('match-action').onchange();assert.ok(!row(2).disabled);
  row(2).onclick();await turn();
  assert.deepEqual(req,[16,'','Test.rfid','A/Café']);assert.ok(get('library').open);
  assert.equal(get('file-action').value,'fileInfo');
  assert.ok(get('files').children[0].focused);
  await click('parent');assert.deepEqual(req,[5,'','','A']);
  assert.equal(get('hex').value,'A');assert.equal(get('name').value,'Draft.rfid');
  pending=true;await click('search');assert.ok(get('query').disabled&&get('search-next').disabled);
  await click('stop');assert.equal(stopCount,1);assert.equal(row(2).textContent,'A/Café/Test.rfid');
  assert.match(get('status').textContent,/Cancelled/);
  pending=true;await click('search');await click('stop');assert.equal(stopCount,2);
  assert.match(row(0).textContent,/No matching files/);
  assert.match(get('status').textContent,/Completed/);
  await click('close');await click('discard');await done;
  assert.equal(get('matches').children.length,0);assert.equal(get('query').value,'');
 }finally{env.restore();}
});
test('RFID file information is scoped, read-only and rejects cross-operation results',()=>{
 const info={operation:'fileInfo',name:'Lab.RfId'};
 for(const name of ['Lab.RfId','Box.raw','Café.RAW','A'.repeat(58)+'.rfid']){
  const size=new TextEncoder().encode(name).length;
  const bytes=encodeRfidRequest({...info,name,folder:'Box'},catalog);
  assert.deepEqual([...bytes.slice(0,12)],[2,19,255,0,0,0,0,0,0,size,3,0]);
  assert.equal(new TextDecoder().decode(bytes.slice(12)),name+'Box');
  assert.equal(encodeRfidRequest({...info,name},catalog)[0],2);
 }
 for(const extra of [{name:'X.txt'},{name:'.rfid'},{name:'../A.raw'},{name:''},{name:null},
   {folder:'A//B'},{name:'A'.repeat(60)+'.raw'},{timeout:2},{protocol:0},{target:1},
   {data:Uint8Array.of(1)},{destination:'B.rfid'}])
  assert.throws(()=>encodeRfidRequest({...info,...extra},catalog));
 const parse=b=>parseRfidStatus(b,7,catalog,{folder:''});
 const report=reportFrame(19,'RFID  EM4100\nSize  74 bytes');
 assert.equal(parse(report).report,'RFID  EM4100\nSize  74 bytes');
 assert.equal(parse(report).record,null);
 assert.throws(()=>parseRfidStatus(report,7,catalog));
 for(let i=0;i<report.length;i++)assert.throws(()=>parse(report.slice(0,i)));
 for(const i of [1,3,16,20,21,22,23,24,25]){
  const bad=report.slice();bad[i]=i===1?2:1;assert.throws(()=>parse(bad));
 }
 assert.throws(()=>parse(reportFrame(19,'bad\x00')));
 assert.throws(()=>parse(reportFrame(19,'x'.repeat(384))));
});
test('RFID RAW status v8 rejects invalid offsets, incompatible stages, missing bytes and unexpected reports',()=>{
 const parse=b=>parseRfidStatus(b,7,catalog,{folder:'Box',withRawProgress:true});
 const complete=rawReportFrame(7,26,26,0,0,'Pairs  1');
 assert.deepEqual(parse(complete).rawProgress,{size:26,offset:26,issue:0,reason:''});
 for(let i=0;i<complete.length;i++)assert.throws(()=>parse(complete.slice(0,i)));
 for(const data of [[1,100,100],[1,100,23],[1,4194305,24],[1,100,24,8],[6,100,99],
  [7,25,25,0,0,'Malformed'],[7,100,99,0,0,'Pairs  1'],[7,100,100],
  [8,100,100],[9,0,0,1,0x108],[9,20,20,1,0x108],[9,20,1,2,0x108],
  [9,20,4,3,0x108],[9,19,8,4,0x108],[9,22,20,7,0x108],[9,20,20,8,0x108],
  [9,23,20,9,0x108],[9,25,24,10,0x108],[9,30,27,11,0x108],[9,27,27,12,0x108],
  [9,30,31,13,0x108],[9,30,24,14,0x108],[9,30,30,15,0x108],[9,30,30,14,0x108,'partial']])
  assert.throws(()=>parse(rawReportFrame(...data)),JSON.stringify(data));
 assert.throws(()=>parseRfidStatus(complete,7,catalog,{folder:'Box'}));
 const wrong=complete.slice();wrong[2]=19;assert.throws(()=>parse(wrong));
 const sizes=[0,9,26,26,26,26,26,20,22,26,25,30,27,27,26],offsets=[0,9,0,4,8,12,16,20,22,20,25,28,25,27,26];
 for(let issue=1;issue<sizes.length;issue++){
  const state=parse(rawReportFrame(9,sizes[issue],offsets[issue],issue,issue===3?0x106:0x108));
  assert.equal(state.rawProgress.issue,issue);assert.ok(state.rawProgress.reason);
  assert.equal(state.report,'');assert.equal(state.pulses,0);assert.equal(state.record,null);
 }
 for(const stage of [1,6,8,9])assert.equal(parse(rawReportFrame(stage,0,0,0,stage===9?1:0)).rawProgress.size,0);
});
test('RFID RAW pair fixes the second file in the selected folder and validates both part positions',()=>{
 const request={operation:'rawPair',name:'Café.AsK.RaW',folder:'Lab'};
 assert.equal(rfidRawPairFile(request.name,1),request.name);
 assert.equal(rfidRawPairFile(request.name,2),'Café.psk.raw');
 assert.equal(rfidRawPairFile('X.Y.Psk.raw',1),'X.Y.ask.raw');
 for(const part of [3,0.5,-1,'2',null,NaN])assert.equal(rfidRawPairFile(request.name,part),null);
 for(const archive of [false,true]){
  const start=encodeRfidRequest({...request,archive},[]);
  assert.deepEqual([...start.slice(0,12)],[archive?3:2,27,255,0,0,0,0,0,0,13,3,+archive]);
  assert.equal(new TextDecoder().decode(start.slice(12)),request.name+'Lab');
 }
 assert.equal(encodeRfidRequest({operation:'rawPair',name:'x'.repeat(55)+'.PSK.raw'},[])[9],63);
 for(const name of ['A.raw','.ask.raw','.a.psk.raw','a.psk.raW.','../a.ask.raw','X.askXraw','A.ßsk.raw',
  'A.ask.raw\n','A.ask.raw\0','a'.repeat(56)+'.psk.raw',null,3]){
  assert.equal(rfidRawPairFile(name),null);
  assert.throws(()=>encodeRfidRequest({...request,name},[]));
 }
 for(const bad of [{protocol:0},{target:1},{timeout:1},{folder:'..'},{archive:true,folder:'a/ASSETS'},
  {destination:'X.psk.raw'},{data:Uint8Array.of(1)},{query:'x'},{favorite:{action:'pin'}}])
  assert.throws(()=>encodeRfidRequest({...request,...bad},catalog));
 const parse=b=>parseRfidStatus(b,7,[],{folder:'',archive:true,withRawProgress:true});
 const report='ASK (.ask.raw)\nPairs  2\nPSK (.psk.raw)\nPairs  4';
 const done=pairFrame(2,7,36,36,0,0,report);
 for(let i=0;i<done.length;i++)assert.throws(()=>parse(done.subarray(0,i)));
 assert.equal(parse(done).report,report);
 assert.deepEqual(parse(done).rawProgress,{part:2,size:36,offset:36,issue:0,reason:''});
 const sliced=Uint8Array.from([0,...done,0]);
 assert.deepEqual(parse(sliced.subarray(1,-1)),parse(done));
 for(const data of [[3,1],[1,1],[2,6],[1,8],[0,1,30,24],[0,9,5,5,1,0x108],
  [1,7,26,26,0,0,report],[2,7,26,26],[2,9,0,0,0,0x105,report]]){
  assert.throws(()=>parse(pairFrame(...data)),JSON.stringify(data));
 }
 assert.equal(parse(pairFrame(2,9,0,0,0,0x105)).rawProgress.part,2);
 assert.equal(parse(pairFrame(1,9,5,5,1,0x108)).rawProgress.reason,'Short header');
 assert.equal(parseRfidStatus(reportFrame(27,report),7,[],{folder:''}).report,report);
});
test('RFID paired status permits one restart at the PSK boundary, rejects regressions and resets on reentry',async()=>{
 let reply=pairFrame(0,1),starts=0;
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20){starts++;return ticket();}
  assert.equal(op,0x21);assert.deepEqual([...p],[7,0,0,0,8]);return reply;
 }),{rawProgress:true});
 await s.start({operation:'rawPair',name:'One.psk.raw'});
 assert.equal((await s.status()).rawProgress.part,0);
 for(const [part,size,offset] of [[1,65536,32768],[2,1024,24],[2,1024,512]]){
  reply=pairFrame(part,1,size,offset);
  assert.equal((await s.status()).rawProgress.offset,offset);
 }
 for(const data of [[1,1,1024,800],[0,1],[2,1,512,64],[2,1,1024,300],[1,9,0,0,0,0x105]]){
  reply=pairFrame(...data);await assert.rejects(s.status(),/Inconsistent RAW/);
 }
 reply=pairFrame(0,6);assert.equal((await s.status()).stage,6);
 reply=pairFrame(2,7,1024,1024,0,0,'ASK\nPSK');assert.equal((await s.status()).report,'ASK\nPSK');
 await s.start({operation:'rawPair',name:'Two.ask.raw'});
 reply=pairFrame(1,9,7,7,1,0x108);assert.equal((await s.status()).rawProgress.part,1);
 assert.equal(starts,2);
 s.dispose();assert.equal(s.lastRaw,null);
});
test('RFID RAW progress is monotone within the ticket and a new file starts fresh',async()=>{
 let reply=rawReportFrame(1,1024,24);
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20)return ticket();
  assert.equal(op,0x21);assert.deepEqual([...p],[7,0,0,0,8]);return reply;
 }),{rawProgress:true});
 await s.start({operation:'rawAnalyze',name:'One.raw'});
 const a=await s.status();assert.equal(a.rawProgress.offset,24);
 a.rawProgress.offset=900;
 reply=rawReportFrame(1,1024,512);assert.equal((await s.status()).rawProgress.offset,512);
 for(const data of [[1,1024,256],[1,2048,1024],[1,0,0],[9,1024,20,9,0x108]]){
  reply=rawReportFrame(...data);
  await assert.rejects(s.status(),/Inconsistent RAW/);
 }
 reply=rawReportFrame(6);assert.equal((await s.status()).stage,6);
 reply=rawReportFrame(8);assert.equal((await s.status()).stage,8);
 await s.start({operation:'rawAnalyze',name:'Two.raw'});
 reply=rawReportFrame(7,26,26,0,0,'Pairs  1');
 assert.equal((await s.status()).rawProgress.size,26);
 s.dispose();assert.equal(s.lastRaw,null);
});
for(const code of [1,3,4,undefined])test('RFID RAW v8 fallback retries only POLL on explicit refusal '+code,async()=>{
 const polls=[];let starts=0;
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20){starts++;return ticket();}
  assert.equal(op,0x21);polls.push([...p]);
  if(p.length===5)throw Object.assign(Error('Rejected'),{deviceStatus:code});
  return reportFrame(18,'Pairs  1');
 }),{rawProgress:true});
 await s.start({operation:'rawAnalyze',name:'Old.RAW'});
 if([3,4].includes(code)){
  assert.equal((await s.status()).report,'Pairs  1');
  assert.equal((await s.status()).rawProgress,undefined);
  assert.deepEqual(polls,[[7,0,0,0,8],[7,0,0,0],[7,0,0,0]]);
 }else{
  await assert.rejects(s.status(),/Rejected/);
  assert.deepEqual(polls,[[7,0,0,0,8]]);
 }
 assert.equal(starts,1);s.dispose();
});
test('RFID Files accepts exact library paths and keeps folder and basename boundaries independent',async()=>{
 const max='é'.repeat(31)+'Z',record='é'.repeat(29)+'.RFID',raw='X'.repeat(59)+'.RaW';
 assert.deepEqual(rfidFileRequest('/sdcard/RfId/'+max+'/',record),{operation:'fileInfo',folder:max,name:record});
 assert.deepEqual(rfidFileRequest('/sdcard/rfid/',raw),{operation:'rawAnalyze',folder:'',name:raw});
 const old=rfidFileRequest('/sdcard/LfRFID/'+max+'/',record);
 assert.deepEqual(old,{operation:'fileInfo',folder:max,name:record,archive:true});
 assert.deepEqual(rfidFileRequest('/sdcard/LFRFID/',raw),{operation:'rawAnalyze',folder:'',name:raw,archive:true});
 const encoded=encodeRfidRequest(old,[]);
 assert.deepEqual([...encoded.slice(0,12)],[3,19,255,0,0,0,0,0,0,63,63,1]);
 assert.equal(new TextDecoder().decode(encoded.slice(12)),record+max);
 for(const edit of [{archive:1},{archive:'yes'},{folder:'Assets/Hidden'},{folder:'.hidden'},{folder:'../rfid'},
  ...['save','load','delete','edit','list','rawList','search','favorites','prepare','rawRename','move','rawDelete'].map(operation=>({operation}))])
  assert.throws(()=>encodeRfidRequest({...old,...edit},[]));
 for(const folder of [null,{},'/assets/rfid','/SDCARD/rfid','/sdcard','/sdcard/RFID2','/sdcard/rfid//',
  '/sdcard/LFRFID2','/SDCARD/lfrfid','/assets/lfrfid','/sdcard/lfrfid//','/sdcard/lfrfid/Assets','/sdcard/lfrfid/../rfid',
  '/sdcard/rfid/.hidden','/sdcard/rfid/../sub','/sdcard/rfid//sub','/sdcard/rfid/Foo/ASSETS',
  '/sdcard/rfid/A./B','/sdcard/rfid/ A','/sdcard/rfid/'+max+'1'])
  assert.equal(rfidFileRequest(folder,raw),null);
 for(const name of [undefined,null,'','.raw','a/One.rfid','bad\\name.raw','X.raw\0','a.txt',' File.raw',
  'Z'+record,'Z'+raw,'A.rfid ','a.raw/','Hidden.raw\n','.secret.rfid','\ud800.raw'])
  assert.equal(rfidFileRequest('/sdcard/rfid',name),null);
 const env=dom(async()=>assert.fail('Invalid paths are local errors'));
 try{
  await assert.rejects(showRfidNative(env.link,{directory:'/assets/rfid',name:record}),/RFID library/);
  assert.equal(env.body.children.length,0);
 }finally{env.restore();}
});
for(const root of ['RFID','LFRFID'])for(const kind of ['record','raw','badRaw','missing','busy'])
test('RFID read-only Files handoff '+root+' '+kind,async()=>{
 const name=kind==='record'?'One.RFID':'Lab.ask.RAW',directory='/sdcard/'+root+'/Box/Café';
 const archive=root==='LFRFID';
 const calls=[];
 let operation;
 const env=dom(async(category,op,p)=>{
  assert.equal(category,0x13);
  if(op===0x20){
   operation=p[1];calls.push(operation);
   assert.deepEqual([...p.slice(0,9)],[archive?3:2,operation,255,0,0,0,0,0,0]);
   assert.equal(p[11],archive?1:0);
   assert.equal(new TextDecoder().decode(p.slice(12,12+p[9])),name);
   assert.equal(new TextDecoder().decode(p.slice(12+p[9])),'Box/Café');
   if(kind==='busy')throw Object.assign(Error('Busy'),{deviceStatus:1});
   return ticket();
  }
  assert.equal(op,0x21);
  if(operation===18){
   assert.deepEqual([...p],[7,0,0,0,8]);
   if(kind==='missing')return rawReportFrame(9,0,0,0,0x105);
   if(kind==='badRaw')return rawReportFrame(9,3,3,1,0x108);
   return rawReportFrame(7,28,28,0,0,'Pairs  2');
  }
  assert.deepEqual(p,ticket());
  return reportFrame(operation,kind==='record'?'RFID  EM4100':'Issue  Short header\nOffset  3 bytes');
 });
 try{
  const file={name,directory,operation:'delete'},done=showRfidNative(env.link,file);
  file.name='Changed.raw';file.directory='/sdcard/elsewhere';
  const d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  assert.ok(d.open&&get('editor').hidden&&get('full-report').hidden&&get('hex').disabled);
  assert.equal(get('close').textContent,'Back to files');
  assert.equal(d.attributes['data-report-open'],'true');
  get('list').onclick();get('load').onclick();get('suggest').onclick();get('read').onclick();await turn();
  assert.deepEqual(calls,[kind==='record'?19:18]);
  if(kind==='busy'||kind==='missing'){
   assert.match(get('status').textContent,kind==='busy'?/busy/:/not found/);
   assert.ok(get('inspect-failure').hidden&&get('stop').hidden);
  }else{
   if(kind==='badRaw'){
    assert.equal(get('detail').textContent,directory.replace(root,root.toLowerCase())+'/'+name);
    assert.match(get('status').textContent,/Short header · Offset 3 bytes/);
    assert.ok(!get('inspect-failure').hidden&&!get('inspect-failure').disabled);
    get('inspect-failure').onclick();get('inspect-failure').onclick();await turn();
    assert.deepEqual(calls,[18,19]);assert.match(get('detail').textContent,/Offset  3 bytes/);
   }
   assert.ok(get('detail').textContent.includes('/sdcard/'+root.toLowerCase()+'/Box/Café/'+name+'\n'));
   assert.ok(get('stop').hidden&&get('full-report').hidden);
  }
  d.listeners.cancel({preventDefault(){}});await done;
  assert.ok(d.removed&&!d.open);assert.equal(get('detail').textContent,'');
 }finally{env.restore();}
});
for(const status of [3,4])test('Unsupported RFID archive root never retries in the library '+status,async()=>{
 let starts=0;
 const env=dom(async(_,op,p)=>{
  assert.equal(op,0x20);assert.equal(p[0],3);assert.equal(p[11],1);starts++;
  throw Object.assign(Error('Refused'),{deviceStatus:status});
 });
 try{
  const done=showRfidNative(env.link,{directory:'/sdcard/LFRFID',name:'Same.raw'});
  const d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  assert.equal(starts,1);assert.ok(get('stop').hidden);
  assert.match(get('status').textContent,/Cannot inspect .*lfrfid/);
  assert.equal(get('detail').textContent,'/sdcard/lfrfid/Same.raw');
  get('close').onclick();await done;assert.equal(starts,1);
 }finally{env.restore();}
});
for(const late of ['active','invalid','done'])test('RFID archive Stop with pending RAW poll '+late,async()=>{
 let resume,release,polls=0,stops=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x20){assert.equal(p[0],3);return ticket();}
  if(op===0x22){stops++;return new Promise(resolve=>release=resolve);}
  assert.equal(op,0x21);assert.equal(p[4],8);
  if(++polls===1)return new Promise(resolve=>resume=resolve);
  return rawReportFrame(8);
 });
 try{
  const done=showRfidNative(env.link,{directory:'/sdcard/lfrfid/Box',name:'A.raw'});
  const get=n=>env.body.children[0].querySelector('[data-'+n+']');
  await turn();
  const pending=get('stop').onclick();
  assert.ok(get('stop').disabled&&get('raw-progress').hidden);
  resume(late==='invalid'?new Uint8Array(3):late==='done'?rawReportFrame(7,128,128,0,0,'Pairs  4'):
   rawReportFrame(1,128,64));
  await turn();
  assert.ok(get('raw-progress').hidden);
  if(late==='done'){
   await pending;assert.equal(stops,0);assert.equal(polls,1);
   assert.match(get('detail').textContent,/A.raw\nPairs  4/);
   assert.equal(get('status').textContent,'Completed');
  }else{
   assert.equal(stops,1);assert.match(get('status').textContent,/Releasing/);
   assert.equal(get('detail').textContent,'/sdcard/lfrfid/Box/A.raw');
   release(Uint8Array.of(0));await pending;assert.equal(polls,2);
   assert.equal(get('status').textContent,'Cancelled');
  }
  assert.ok(get('stop').hidden&&get('raw-progress').hidden);
  get('close').onclick();await done;
 }finally{env.restore();}
});
for(const mode of ['report','short','missing','stop','lost','unsupported','busy'])for(const root of ['rfid','lfrfid'])
test('RFID Files checks the pair in the original folder, '+root+' '+mode,async()=>{
 const archive=root==='lfrfid',directory='/sdcard/'+root+'/Box/Café',name='Draft.PsK.RAW';
 let operation,stopped=0,release;
 const starts=[];
 const env=dom(async(_,op,p)=>{
  if(op===0x20){
   operation=p[1];
   assert.equal(p[0],archive?3:2);assert.equal(p[11],Number(archive));
   assert.equal(new TextDecoder().decode(p.slice(12+p[9])),'Box/Café');
   starts.push([operation,new TextDecoder().decode(p.slice(12,12+p[9]))]);
   if(operation===27&&(mode==='unsupported'||mode==='busy'))
    throw Object.assign(Error('Denied'),{deviceStatus:mode==='busy'?1:3});
   return ticket();
  }
  if(op===0x22){assert.deepEqual(p,ticket());stopped++;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  if(operation===19)return reportFrame(19,'Header  Malformed\nSize  3 bytes');
  assert.deepEqual([...p],[7,0,0,0,8]);
  if(operation===18)return rawReportFrame(7,28,28,0,0,'Pairs  2');
  if(mode==='short')return pairFrame(1,9,3,3,1,0x108);
  if(mode==='missing')return pairFrame(1,9,0,0,0,0x105);
  if(mode==='stop')return stopped?pairFrame(0,8):pairFrame(2,1,100,60);
  if(mode==='lost')return new Promise(resolve=>release=resolve);
  return pairFrame(2,7,36,36,0,0,'ASK (.ask.raw)\nPairs  2\nPSK (.psk.raw)\nPairs  4');
 });
 try{
  const done=showRfidNative(env.link,{name,directory});
  const d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  const pair=get('raw-pair');
  assert.ok(!pair.hidden&&!pair.disabled&&get('editor').hidden);
  pair.onclick();pair.onclick();await turn();
  assert.deepEqual(starts,[[18,name],[27,name]]);
  assert.ok(pair.hidden&&pair.disabled&&get('editor').hidden);
  assert.doesNotMatch(get('detail').textContent,/Pairs  2$/);
  if(mode==='report'){
   assert.equal(get('detail').textContent,'RAW pair · '+directory+'/'+name+
    '\nASK (.ask.raw)\nPairs  2\nPSK (.psk.raw)\nPairs  4');
   assert.equal(get('status').textContent,'Completed');
  }else if(mode==='short'){
   assert.match(get('status').textContent,/ASK \(1\/2\) · Short header · Offset 3 bytes/);
   assert.equal(get('detail').textContent,directory+'/Draft.ask.raw');
   get('inspect-failure').onclick();get('inspect-failure').onclick();await turn();
   assert.deepEqual(starts.at(-1),[19,'Draft.ask.raw']);
   assert.equal(get('detail').textContent,'File information · '+directory+'/Draft.ask.raw\nHeader  Malformed\nSize  3 bytes');
   assert.ok(!pair.hidden&&get('inspect-failure').hidden);
  }else if(mode==='missing'){
   assert.match(get('status').textContent,/ASK \(1\/2\) · Both .ask.raw and .psk.raw/);
   assert.equal(get('detail').textContent,directory+'/Draft.ask.raw');
   assert.ok(get('inspect-failure').hidden);
  }else if(mode==='stop'){
   assert.match(get('status').textContent,/PSK \(2\/2\) · 60%/);
   assert.ok(!get('raw-progress').hidden);
   await get('stop').onclick();assert.equal(stopped,1);
   assert.equal(get('status').textContent,'Cancelled');assert.ok(get('raw-progress').hidden);
  }else if(mode==='lost'){
   env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));
   release(pairFrame(2,7,28,28,0,0,'Stale pair'));await done;
   assert.equal(stopped,0);
  }else assert.match(get('status').textContent,mode==='busy'?/busy/:/RAW pair analysis unavailable/);
  if(mode!=='lost'){get('close').onclick();await done;}
  pair.onclick();await turn();assert.equal(starts.length,mode==='short'?3:2);
  assert.ok(d.removed&&!d.open);assert.equal(get('detail').textContent,'');
 }finally{env.restore();}
});
test('RFID Files shows checked bytes only during analysis and clears the bar on Stop',async()=>{
 let stopped=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x20)return ticket();
  if(op===0x22){assert.deepEqual(p,ticket());stopped=true;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  return stopped?rawReportFrame(8):rawReportFrame(1,4194304,3145728);
 });
 try{
  const done=showRfidNative(env.link,{directory:'/sdcard/rfid',name:'A.raw'});
  const d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  const meter=get('raw-progress');
  assert.ok(!meter.hidden&&meter.max===4194304&&meter.value===3145728);
  assert.match(get('status').textContent,/75% · 3145728 \/ 4194304 bytes/);
  assert.equal(get('detail').textContent,'/sdcard/rfid/A.raw');
  await get('stop').onclick();
  assert.ok(stopped&&meter.hidden&&get('full-report').hidden);
  assert.match(get('status').textContent,/Cancelled/);
  get('close').onclick();await done;
  assert.equal(meter.value,0);
 }finally{env.restore();}
});
for(const lost of [false,true])test('RFID Files pending RAW handoff drains once, disconnect '+lost,async()=>{
 let finish;
 const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x20)return new Promise(resolve=>finish=resolve);
  assert.equal(op,0x22);assert.deepEqual(p,ticket());return Uint8Array.of(0);
 });
 try{
  const done=showRfidNative(env.link,{directory:'/sdcard/rfid',name:'A.raw'});
  const d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();assert.ok(!get('stop').disabled);
  if(lost){
   env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));
  }else{
   get('close').onclick();get('close').onclick();
  }
  assert.ok(d.open);finish(ticket());await done;
  assert.deepEqual(calls,lost?[0x20]:[0x20,0x22]);
  assert.ok(d.removed&&!d.open);
 }finally{env.restore();}
});
test('RFID file information leaves the draft and both browser pages intact',async()=>{
 let request,error=0;
 const rawReport='Header  RAW v1\nSize  26 bytes\nModified\nUnavailable\nCarrier  125000 Hz\n'+
  'Duty  50.0%\nBlock limit  2048 bytes\nBody  Not checked';
 const recordReport='RFID  Legacy I40134\nInvalid length\nSize  512 bytes\nModified\n2026-12-22 08:10:12\n'+
  'Issue  Wrong length\nLine  33\nStored  33 bytes\nExpected  3 bytes';
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   request=[p[1],new TextDecoder().decode(p.slice(12,12+p[9])),p[0]];
   return ticket();
  }
  assert.equal(op,0x21);
  const [operation]=request;
  if(operation===19){
   const b=reportFrame(19,error?'':request[1].endsWith('.raw')?rawReport:recordReport);
   if(error){b[1]=9;new DataView(b.buffer).setUint32(8,error,true);}
   return b;
  }
  assert.ok(operation===5||operation===17);
  return frame({operation,record:false,files:[operation===5?'Sample.rfid':'Bench.raw']});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  await turn();get('name').value='Draft.rfid';get('hex').value='A';get('hex').oninput();
  for(const raw of [false,true]){
   const prefix=raw?'raw-':'',name=raw?'Bench.raw':'Sample.rfid';
   get(prefix+'list').onclick();await turn();
   const row=get(prefix+'files').children[0];
   get(raw?'raw-action':'file-action').value='fileInfo';
   row.onclick();await turn();assert.deepEqual(request,[19,name,2]);
   const detail='File information · /sdcard/rfid/'+name+'\n'+(raw?rawReport:recordReport);
   assert.equal(get('detail').textContent,detail);
   const expand=get('full-report');
   assert.ok(!expand.hidden&&!expand.disabled&&get('stop').hidden);
   get('editor').scrollTop=316;get('feedback').scrollTop=90;expand.onclick();
   assert.equal(expand.attributes['aria-expanded'],'true');
   assert.equal(d.attributes['data-report-open'],'true');
   assert.equal(expand.textContent,'Back to editor');
   assert.ok(get('editor').hidden&&get('hex').disabled&&get('close').hidden&&get('feedback').focused);
   assert.equal(get('feedback').scrollTop,0);
   get('editor').scrollTop=0;
   get('list').onclick();get('raw-list').onclick();await turn();
   assert.deepEqual(request,[19,name,2]);assert.equal(get('detail').textContent,detail);
   if(raw)expand.onclick();
   else{
    let cancelled=false;
    d.listeners.cancel({preventDefault(){cancelled=true;}});
    assert.ok(cancelled);
   }
   assert.equal(expand.attributes['aria-expanded'],'false');
   assert.ok(!get('editor').hidden&&!get('hex').disabled&&!get('close').hidden&&expand.focused);
   assert.ok(d.open&&get('discard-panel').hidden);
   assert.equal(get('editor').scrollTop,316);assert.equal(get('detail').textContent,detail);
   assert.equal(get(prefix+'files').children[0],row);
   assert.equal(get('hex').value,'A');assert.equal(get('name').value,'Draft.rfid');
   for(const [code,reason] of [[0x105,/File not found/],[0x101,/Not enough memory/],[1,/Cannot inspect/]]){
    error=code;row.onclick();await turn();assert.match(get('status').textContent,reason);
    assert.equal(get('detail').textContent,'');assert.equal(get(prefix+'files').children[0],row);
    assert.ok(expand.hidden&&expand.disabled&&!get('stop').hidden);
    expand.onclick();assert.ok(!get('editor').hidden);
   }
   error=0;
  }
  get('close').onclick();await turn();get('discard').onclick();await done;
 }finally{env.restore();}
});
test('RFID expanded report disconnect retires the view, blocks stale controls and sends no operation',async()=>{
 const calls=[];
 const env=dom(async(_,op)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20)return ticket();
  if(op===0x21)return reportFrame(11,'Memory plan');
  throw Error('Unexpected traffic');
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  await turn();
  const expand=get('full-report');
  assert.ok(expand.hidden&&expand.disabled);
  get('protocol').value='0';get('layout').onclick();await turn();
  expand.onclick();assert.ok(get('editor').hidden);
  env.link.connected=false;env.link.dispatchEvent(new Event('disconnected'));
  await done;
  expand.onclick();get('layout').onclick();await turn();
  assert.ok(d.removed&&!d.open);
  assert.equal(get('detail').textContent,'');
  assert.deepEqual(calls,[0x23,0x20,0x21]);
 }finally{env.restore();}
});
test('RFID RAW diagnostics require a scoped path and return only validated pages or reports',()=>{
 const list={operation:'rawList'},analyze={operation:'rawAnalyze',name:'Lab.RAW'};
 assert.deepEqual([...encodeRfidRequest(list,catalog)],[2,17,255,0,0,0,0,0,0,0,0,0]);
 const bytes=encodeRfidRequest({...analyze,folder:'Box'},catalog);
 assert.deepEqual([...bytes.slice(0,12)],[2,18,255,0,0,0,0,0,0,7,3,0]);
 assert.equal(new TextDecoder().decode(bytes.slice(12)),'Lab.RAWBox');
 for(const request of [list,analyze]){
  for(const bad of [{protocol:0},{target:1},{timeout:1},{folder:'../Box'},{data:Uint8Array.of(0)},
                    {destination:'test.raw'},{name:'A/B.raw'},{name:'x'.repeat(60)+'.raw'}])
   assert.throws(()=>encodeRfidRequest({...request,...bad},catalog));
 }
 for(const name of ['',null,'.raw','abc.rfid',' .raw','x.raw\n'])
  assert.throws(()=>encodeRfidRequest({...analyze,name},catalog));
 const page=frame({operation:17,record:false,files:['Bench','Z.PSK.RAW']});page[20]=1;
 const parse=b=>parseRfidStatus(b,7,catalog,{folder:'Box',entry:'A'});
 assert.deepEqual(parse(page).files,['Bench','Z.PSK.RAW']);
 assert.throws(()=>parseRfidStatus(page,7,catalog,{folder:'',entry:'Bench'}));
 assert.throws(()=>parse(frame({operation:17,record:false,files:['Wrong.rfid']})));
 assert.throws(()=>parse(frame({operation:17,record:false,files:['.raw']})));
 assert.throws(()=>parse(frame({operation:18,record:false})));
 const report=reportFrame(18,'Pairs  4\nWarnings  0');
 assert.equal(parse(report).report,'Pairs  4\nWarnings  0');
 for(const b of [page,report]){
  for(let i=0;i<b.length;i++)assert.throws(()=>parse(b.subarray(0,i)));
  for(const i of [1,3,16,21]){const bad=b.slice();bad[i]=i===1?2:1;assert.throws(()=>parse(bad));}
 }
 assert.throws(()=>parse(reportFrame(18,'bad\x00')));
 assert.throws(()=>parse(reportFrame(18,'x'.repeat(384))));
});
test('RFID RAW browser keeps drafts and file selections separate, handles stale rows and release',async()=>{
 let req,fail=false,pending=false,stops=0;
 const calls=[];
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   assert.equal(p[0],2);assert.ok([17,18,19,27].includes(p[1]));
   req=[p[1],new TextDecoder().decode(p.slice(12,12+p[9])),new TextDecoder().decode(p.slice(12+p[9]))];
   calls.push(req);return ticket();
  }
  if(op===0x22){stops++;pending=false;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  const [operation,name,folder]=req;
  if(operation===19)return reportFrame(19,'Header  Malformed\nIssue  Invalid duty\nOffset  12 bytes');
  if(operation===27)return reportFrame(27,'ASK (.ask.raw)\nPairs  4\nPSK (.psk.raw)\nPairs  8');
  if(operation===18){
   if(pending||fail){
    const b=reportFrame(18,'');b[1]=pending?1:9;b[3]=Number(pending);
    if(fail)new DataView(b.buffer).setUint32(8,fail,true);
    return b;
   }
   return reportFrame(18,'Pairs  4');
  }
  const files=folder?['Bench.ask.raw']:name?['Lab']:['A.raw'];
  const page=frame({operation,files,record:false});page[20]=Number(!!name);page[23]=Number(!folder&&!name);
  return page;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get('raw-'+k).onclick();await turn();};
  const row=()=>get('raw-files').children[0];
  await turn();get('name').value='Draft.rfid';get('hex').value='A';get('hex').oninput();
  await click('list');const stale=row();assert.equal(get('raw-next').disabled,false);
  await click('next');assert.deepEqual(req,[17,'A.raw','']);
  stale.onclick();await turn();assert.equal(calls.length,2);
  row().onclick();await turn();assert.deepEqual(req,[17,'','Lab']);
  row().onclick();await turn();assert.deepEqual(req,[18,'Bench.ask.raw','Lab']);
  assert.match(get('detail').textContent,/Lab\/Bench\.ask\.raw\nPairs  4/);
  assert.ok(!get('raw-pair').hidden);
  get('full-report').onclick();assert.ok(get('editor').hidden);
  get('raw-pair').onclick();await turn();
  assert.deepEqual(req,[27,'Bench.ask.raw','Lab']);
  assert.ok(get('raw-pair').hidden&&!get('editor').hidden&&row());
  assert.match(get('detail').textContent,/PSK \(.psk.raw\)\nPairs  8$/);
  assert.equal(get('hex').value,'A');assert.equal(get('name').value,'Draft.rfid');
  fail=0x108;row().onclick();await turn();assert.match(get('status').textContent,/Malformed RAW/);
  const inspect=get('inspect-failure');
  assert.equal(inspect.hidden,false);assert.equal(inspect.disabled,false);
  assert.equal(get('detail').textContent,'/sdcard/rfid/Lab/Bench.ask.raw');
  inspect.onclick();inspect.onclick();await turn();
  assert.deepEqual(req,[19,'Bench.ask.raw','Lab']);assert.equal(inspect.hidden,true);
  assert.equal(calls.filter(([op])=>op===19).length,1);
  assert.match(get('detail').textContent,/Lab\/Bench\.ask\.raw\nHeader  Malformed\nIssue  Invalid duty\nOffset  12 bytes$/);
  fail=0x105;row().onclick();await turn();assert.match(get('status').textContent,/RAW file not found/);
  assert.equal(inspect.hidden,true);
  assert.equal(get('detail').textContent,'');fail=false;
  await click('parent');assert.deepEqual(req,[17,'A.raw','']);assert.ok(row().focused);
  await click('prev');assert.deepEqual(req,[17,'','']);
  pending=true;row().onclick();await turn();assert.ok(get('raw-list').disabled);
  get('stop').onclick();await turn();assert.equal(stops,1);
  assert.equal(get('hex').value,'A');assert.equal(get('name').value,'Draft.rfid');
  get('close').onclick();await turn();get('discard').onclick();await done;
  assert.equal(get('raw-files').children.length,0);assert.equal(get('raw-folder').textContent,'');
 }finally{env.restore();}
});
test('RFID memory plan requires just the protocol and config has a fixed, empty request',()=>{
 const data=new Uint8Array(5);
 assert.deepEqual([...encodeRfidRequest({operation:'layout',protocol:0},catalog)],[1,11,0,0,0,0,0,0,0,0,0,0]);
 for(const item of [{},{protocol:0,data},{protocol:0,name:'x.rfid'},{protocol:254},{protocol:0,timeout:1},{protocol:0,target:1}]){
  assert.throws(()=>encodeRfidRequest({operation:'layout',...item},catalog));
 }
 const request={operation:'config',target:1,timeout:0};
 assert.deepEqual([...encodeRfidRequest(request,catalog)],[1,12,255,1,0,0,0,0,0,0,0,0]);
 for(const item of [{protocol:0},{target:0},{timeout:1},{data},{name:'x.rfid'},{destination:'y.rfid'}]){
  assert.throws(()=>encodeRfidRequest({...request,...item},catalog));
 }
 const reading=Uint8Array.from([...frame({stage:2,operation:12,active:true,record:false}),0,0]);
 assert.equal(parseRfidStatus(reading,7,catalog).report,'');
 reading[2]=11;assert.throws(()=>parseRfidStatus(reading,7,catalog));
 for(const operation of [11,12,13,14,15,16]){
  assert.throws(()=>parseRfidStatus(frame({operation}),7,catalog));
 }
 assert.throws(()=>parseRfidStatus(reportFrame(13,'Invalid'),7,catalog));
});
function locateFrame(position,cursor,files,mask=0,more=false,operation=16){
 const data=frame({operation,record:false,files});
 data[20]=mask;data[23]=Number(more);
 const prefix=new TextEncoder().encode(cursor);
 return Uint8Array.from([...data.slice(0,24),position&255,position>>8,prefix.length,...prefix,...data.slice(24)]);
}
test('RAW Locate validates the exact mixed page, cursor class and maximum response',()=>{
 const encode=(name,params={})=>encodeRfidRequest({operation:'rawLocate',name,...params},catalog);
 assert.deepEqual([...encode('A.RAW').slice(0,12)],[2,26,255,0,0,0,0,0,0,5,0,0]);
 for(const name of ['',null,'..','/a','a/b.raw','.bad','é'.repeat(32)])assert.throws(()=>encode(name));
 for(const extra of [{protocol:0},{target:1},{timeout:1},{folder:'../Lab'},{destination:'Z.raw'},{data:Uint8Array.of(0)}])
  assert.throws(()=>encode('A.RAW',extra));
 const parse=(b,entry='C.RAW',folder='Box')=>parseRfidStatus(b,7,catalog,{folder,entry});
 const b=locateFrame(9,'A.raw',['B','C.RAW'],1,false,26);
 assert.deepEqual(parse(b).location,{position:9,cursor:'A.raw'});
 assert.equal(parse(b).folderMask,1);
 for(let n=0;n<b.length;n++)assert.throws(()=>parse(b.slice(0,n)));
 for(const [i,v] of [[1,8],[2,16],[3,4],[16,1],[20,0],[20,7],[22,1],[23,1],[24,8],[25,16],[26,64]]){
  const bad=b.slice();bad[i]=v;assert.throws(()=>parse(bad));
 }
 assert.throws(()=>parse(b,'c.RAW'));
 assert.throws(()=>parse(locateFrame(9,'A.raw',['B.rfid','C.RAW'],0,false,26)));
 assert.throws(()=>parse(locateFrame(8,'A.rfid',['C.RAW'],0,false,26),'C.RAW','x'.repeat(63)));
 const rows=Array.from({length:8},(_,i)=>i+'x'.repeat(58)+'.RAW');
 const full=locateFrame(4095,'-'.repeat(59)+'.raw',rows,0,false,26);
 assert.equal(full.length,602);
 assert.equal(parse(full,rows[7],'x'.repeat(63)).location.position,4095);
 full[23]=1;assert.throws(()=>parse(full,rows[7]));
});
test('RAW links from favorites and search retain the correct page, history and draft',async()=>{
 const starts=[],path=['Lab/Box','Test.RAW'],before=Array.from({length:8},(_,i)=>i+'.raw');
 let replaced=false,missing=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20){
   const read=b=>new TextDecoder().decode(b);
   assert.equal(p[0],2);const begin=12+p[8];
   starts.push([p[1],read(p.slice(begin,begin+p[9])),read(p.slice(begin+p[9]))]);
   return ticket();
  }
  assert.equal(op,0x21);
  const [operation,name,folder]=starts.at(-1);
  if(operation===23)return favoriteFrame([path,['','Note.rfid']]);
  if(operation===20)return pathFrame([path]);
  if(operation===17){
   const files=name?['Test.RAW']:[folder?'Box':'Lab'];
   const b=frame({operation,record:false,files});b[20]=name?0:1;return b;
  }
  assert.equal(operation,26);
  if(missing){const b=frame({operation,stage:9,record:false});b[8]=5;b[9]=1;return b;}
  if(name==='7.raw')return locateFrame(15,'-.raw',before,0,true,26);
  return locateFrame(16,'7.raw',[name],Number(replaced),false,26);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=k=>d.querySelector('[data-'+k+']');
  const click=async k=>{get(k).onclick();await turn();};
  const row=()=>get('raw-files').children[0];
  await turn();get('name').value='Draft.rfid';get('hex').value='ABC';get('hex').oninput();
  await click('favorites');const favorite=get('favorite-files').children[0];
  get('favorite-action').value='rawAnalyze';get('favorite-action').onchange();
  assert.ok(get('favorite-files').children[1].disabled&&!favorite.disabled);
  get('favorite-action').value='open';get('favorite-action').onchange();
  replaced=true;favorite.onclick();await turn();assert.match(get('status').textContent,/now a folder/);
  assert.equal(get('raw-files').children.length,0);
  get('raw-action').value='pin';
  replaced=false;favorite.onclick();await turn();assert.deepEqual(starts.at(-1),[26,'Test.RAW','Lab/Box']);
  assert.equal(get('raw-action').value,'fileInfo');
  assert.ok(get('raw-panel').open&&row().focused);assert.equal(row().attributes['aria-current'],'true');
  assert.match(get('status').textContent,/Page 3 · Row 1/);assert.equal(row().textContent,'Test.RAW');
  const stale=row();await click('raw-prev');assert.deepEqual(starts.at(-1),[26,'7.raw','Lab/Box']);
  assert.ok(get('raw-files').children[7].focused);assert.ok(!get('raw-next').disabled);
  const count=starts.length;stale.onclick();await turn();assert.equal(starts.length,count);
  await click('raw-next');assert.deepEqual(starts.at(-1),[17,'7.raw','Lab/Box']);
  get('raw-entry').value='Gone.raw';missing=true;await click('raw-locate');
  assert.match(get('status').textContent,/Entry not found/);assert.equal(row().textContent,'Test.RAW');
  get('raw-entry').value='Test.RAW';missing=false;await click('raw-locate');
  assert.ok(row().focused);assert.equal(get('raw-folder').textContent,'/sdcard/rfid/Lab/Box');
  await click('raw-parent');assert.deepEqual(starts.at(-1),[17,'','Lab']);assert.ok(row().focused);
  assert.equal(get('raw-entry').value,'');
  await click('raw-parent');assert.deepEqual(starts.at(-1),[17,'','']);assert.ok(get('raw-parent').disabled);
  get('query').value='Test';await click('search');
  get('match-action').value='open';get('matches').children[0].onclick();await turn();
  assert.deepEqual(starts.at(-1),[26,'Test.RAW','Lab/Box']);assert.ok(row().focused);
  assert.equal(get('hex').value,'ABC');assert.equal(get('name').value,'Draft.rfid');
  assert.ok(starts.every(([op])=>[17,20,23,26].includes(op)));
  await click('close');get('discard').onclick();await done;
 }finally{env.restore();}
});
test('RFID Locate matches exact UTF-8 entries, directory limits and a scoped cursor',()=>{
 const encode=(name,params={})=>encodeRfidRequest({operation:'locate',name,...params},catalog);
 const bytes=s=>[...new TextEncoder().encode(s)];
 assert.deepEqual([...encode('Café',{folder:'Box'})],[2,16,255,0,0,0,0,0,0,5,3,0,...bytes('CaféBox')]);
 assert.deepEqual([...encode('A.RFID')],[2,16,255,0,0,0,0,0,0,6,0,0,...bytes('A.RFID')]);
 for(const name of ['',null,'/','a/b','a\\x','x\0','..','.file',' file','file.','é'.repeat(32)])
  assert.throws(()=>encode(name));
 for(const params of [{timeout:1},{protocol:0},{target:1},{data:Uint8Array.of(1)},{destination:'Y.rfid'},
  {folder:null},{folder:'../B'},{hz:1},{duty:1}])assert.throws(()=>encode('X',params));
 const parse=(b,entry='Café',folder='Box')=>parseRfidStatus(b,7,catalog,{folder,entry});
 const page=locateFrame(9,'A.rfid',['B.rfid','Café','D.RFID'],2);
 const state=parse(page);
 assert.deepEqual(state.location,{position:9,cursor:'A.rfid'});assert.equal(state.folderMask,2);
 assert.deepEqual(state.files,['B.rfid','Café','D.RFID']);assert.equal(state.more,false);
 for(let n=0;n<page.length;n++)assert.throws(()=>parse(page.slice(0,n)));
 for(const [i,value] of [[1,8],[2,5],[3,4],[16,1],[20,0],[20,10],[22,1],[23,1],[24,8],[24,1],[25,16],[26,64],[27,255]]){
  const bad=page.slice();bad[i]=value;assert.throws(()=>parse(bad));
 }
 assert.throws(()=>parse(page,'café'));assert.throws(()=>parse(page,'Café','a'.repeat(58)));
 assert.throws(()=>parseRfidStatus(page,7,catalog,{entry:'Café'}));
 assert.throws(()=>parseRfidStatus(page,7,catalog,{folder:'Box'}));
 for(const cursor of ['','B.rfid','Café','A/Folder','../X','assets','A\0B'])
  assert.throws(()=>parse(locateFrame(9,cursor,['B.rfid','Café'],2)));
 assert.throws(()=>parse(locateFrame(9,'A'.repeat(59),['B.rfid','Café'],2),'Café','Boxx'));
 assert.deepEqual(parse(locateFrame(0,'',['Café'],1)).location,{position:0,cursor:''});
 const rows=Array.from({length:8},(_,i)=>i+'x'.repeat(57)+'.rfid');
 const full=locateFrame(4095,'-'.repeat(58)+'.rfid',rows);
 assert.equal(full.length,602);assert.equal(parse(full,rows[7]).location.position,4095);
 full[23]=1;assert.throws(()=>parse(full,rows[7]));
 full[24]=247;assert.ok(parse(full,rows[7]).more);
 for(const stage of [1,6,8,9]){
  const b=frame({operation:16,stage,record:false,active:stage<7});
  if(stage===9)b[8]=1;
  assert.equal(parse(b).location,undefined);
  for(let i=16;i<24;i++){const bad=b.slice();bad[i]=1;assert.throws(()=>parse(bad));}
  assert.throws(()=>parse(Uint8Array.from([...b,0,0,0])));
 }
});
test('RFID Locate never reissues an uncertain request or accepts a different entry',async()=>{
 for(const failure of [3,4,'lost','stale']){
  const calls=[];
  const s=session(async(_,op,p)=>{
   calls.push(op);
   if(op===0x20){
    if(failure==='lost')throw Error('lost');
    if(failure==='stale')return ticket();
    throw Object.assign(Error('refused'),{deviceStatus:failure});
   }
   if(op===0x22){assert.equal(p.length,failure==='lost'?0:4);return Uint8Array.of(0);}
   return locateFrame(0,'',['B.rfid']);
  });
  const req={operation:'locate',name:'A.rfid'};
  if(failure==='stale'){
   await s.start(req);req.name='B.rfid';await assert.rejects(s.status(),/requested entry/);
  }else await assert.rejects(s.start(req),failure==='lost'?/lost/:/firmware or filename/);
  if(typeof failure==='string'){
   assert.equal(s.attempted,true);await assert.rejects(s.start(req));await s.stop();
  }else assert.equal(s.attempted,false);
  assert.equal(calls.filter(op=>op===0x20).length,1);s.dispose();
 }
});
test('RFID Locate jumps to the matching row, walks back and preserves edits on missing entries',async()=>{
 const starts=[],rows=Array.from({length:27},(_,i)=>String(i).padStart(2,'0')+'.rfid');
 rows[15]='15-folder';
 let fail=false,stops=0,waiting=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20){
   const read=b=>new TextDecoder().decode(b);
   assert.equal(p[0],2);assert.ok([5,16].includes(p[1]));
   starts.push([p[1],read(p.subarray(12,12+p[9])),read(p.subarray(12+p[9]))]);
   return ticket();
  }
  if(op===0x22){stops++;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  const [operation,name,folder]=starts.at(-1);
  if(fail||waiting){
   const b=frame({operation,stage:fail?9:stops?8:1,active:!fail&&!stops,record:false});
   if(fail)new DataView(b.buffer).setInt32(8,0x105,true);
   return b;
  }
  const position=rows.indexOf(name);
  const start=operation===16?position-position%8:position+1;
  const files=folder?[]:rows.slice(start,start+8),mask=start===8?128:0,more=!folder&&start+8<rows.length;
  if(operation===16)return locateFrame(position,rows[start-1]??'',files,mask,more);
  const b=frame({operation,record:false,files});b[20]=mask;b[23]=Number(more);return b;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  const click=async n=>{get(n).onclick();await turn();};
  await turn();assert.equal(starts.length,0);assert.match(d.innerHTML,/data-locate>Find in library/);
  await click('locate');assert.equal(starts.length,0);assert.match(get('status').textContent,/exact/);
  get('hex').value='1234';get('name').value='Draft.rfid';get('destination').value='New.rfid';
  get('entry').value=rows[18];
  get('delete-confirm').checked=true;
  get('locate').onclick();await click('locate');
  assert.deepEqual(starts,[[16,rows[18],'']]);assert.ok(!get('delete-confirm').checked);
  assert.match(get('status').textContent,/Page 3 · Row 3/);
  const found=get('files').children[2];assert.ok(found.focused);assert.equal(found.textContent,rows[18]);
  assert.deepEqual(get('files').children.filter(b=>b.attributes?.['aria-current']==='true'),[found]);
  assert.ok(!get('prev').disabled&&!get('next').disabled);
  await click('next');assert.deepEqual(starts.at(-1),[5,rows[23],'']);assert.ok(get('next').disabled);
  await click('prev');assert.deepEqual(starts.at(-1),[5,rows[15],'']);
  const saved=get('files').children[0];
  fail=true;await click('prev');assert.match(get('status').textContent,/exact name/);
  assert.equal(get('files').children[0],saved);assert.ok(!get('prev').disabled);
  fail=false;waiting=true;await click('prev');assert.match(get('status').textContent,/Finding/);
  assert.ok(get('locate').disabled&&get('entry').disabled);await get('stop').onclick();await turn();assert.equal(stops,1);
  assert.equal(get('files').children[0],saved);assert.match(get('status').textContent,/cancel/i);
  waiting=false;await click('prev');assert.deepEqual(starts.at(-1),[16,rows[15],'']);
  assert.ok(get('files').children[7].focused);assert.equal(get('files').children[7].textContent,'Folder · 15-folder');
  assert.equal(get('hex').value,'1234');assert.equal(get('name').value,'Draft.rfid');
  assert.equal(get('entry').value,rows[18]);
  assert.equal(get('destination').value,'New.rfid');
  const n=starts.length;found.onclick();await turn();assert.equal(starts.length,n);
  get('files').children[7].onclick();await turn();assert.deepEqual(starts.at(-1),[5,'',rows[15]]);
  assert.equal(get('entry').value,'');assert.equal(get('name').value,'');
  get('name').value='Missing';fail=true;await click('locate');assert.deepEqual(starts.at(-1),[16,'Missing',rows[15]]);
  assert.match(get('status').textContent,/not found/i);fail=false;
  await click('parent');assert.deepEqual(starts.at(-1),[5,rows[7],'']);
  await click('prev');assert.deepEqual(starts.at(-1),[5,'','']);assert.ok(get('prev').disabled);
  get('entry').value='pending';get('close').onclick();await done;assert.equal(get('entry').value,'');
 }finally{env.restore();}
});
test('RFID library preparation has a fixed request and no radio or data payload',()=>{
 const request={operation:'prepare'};
 assert.deepEqual([...encodeRfidRequest(request,catalog)],[1,15,255,0,0,0,0,0,0,0,0,0]);
 for(const extra of [{protocol:0},{protocol:254},{target:1},{timeout:1},{data:Uint8Array.of(1)},
  {name:'file.rfid'},{name:null},{destination:'other.rfid'},{hz:125000},{duty:500},{folder:'A'},{folder:''}])
  assert.throws(()=>encodeRfidRequest({...request,...extra},catalog));
 for(const stage of [1,6,7,8,9]){
  const bytes=frame({operation:15,stage,record:false,active:stage<7});
  if(stage===6)bytes[12]=1;
  if(stage===9)bytes[8]=1;
  assert.equal(parseRfidStatus(bytes,7,catalog).stage,stage);
  for(let i=16;i<24;i++){
   const copy=bytes.slice();copy[i]=1;
   assert.throws(()=>parseRfidStatus(copy,7,catalog));
  }
 }
 for(const stage of [0,2,3,4,5,10])
  assert.throws(()=>parseRfidStatus(frame({operation:15,stage,active:true,record:false}),7,catalog));
 assert.throws(()=>parseRfidStatus(frame({operation:16,record:false}),7,catalog));
 assert.throws(()=>parseRfidStatus(frame({operation:17,record:false}),7,catalog));
 assert.throws(()=>parseRfidStatus(reportFrame(15,'extra'),7,catalog));
});
test('RFID library check is explicit, preserves edits and reports success, failure and cancellation',async()=>{
 let starts=0,stops=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   starts++;
   assert.deepEqual([...p],[1,15,255,0,0,0,0,0,0,0,0,0]);
   if(starts===4)throw Object.assign(Error('Invalid operation'),{deviceStatus:4});
   return ticket();
  }
  assert.deepEqual(p,ticket());
  if(op===0x22){stops++;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  const stage=starts===1?7:starts===2?9:stops?8:1;
  const bytes=frame({operation:15,record:false,active:stage===1,stage});
  if(stage===9)bytes[8]=1;
  return bytes;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=s=>d.querySelector('[data-'+s+']');
  await turn();assert.equal(starts,0);assert.match(d.innerHTML,/data-prepare>Check or create/);
  get('name').value='Example.rfid';get('hex').value='0102030405';get('delete-confirm').checked=true;
  get('prepare').onclick();get('prepare').onclick();await turn();
  assert.equal(starts,1);assert.equal(get('delete-confirm').checked,false);
  assert.match(get('status').textContent,/Library ready at \/sdcard\/rfid/);
  get('prepare').onclick();await turn();
  assert.match(get('status').textContent,/Check .*microSD/);
  assert.doesNotMatch(get('status').textContent,/ready/i);
  get('prepare').onclick();await turn();
  assert.match(get('status').textContent,/Checking/);assert.equal(get('list').disabled,true);
  await get('stop').onclick();await turn();
  assert.equal(stops,1);assert.match(get('status').textContent,/cancel/i);
  assert.equal(get('prepare').disabled,false);
  get('prepare').onclick();await turn();assert.equal(starts,4);
  assert.match(get('status').textContent,/does not support checking/);
  assert.equal(get('name').value,'Example.rfid');assert.equal(get('hex').value,'0102030405');
  get('close').onclick();await done;assert.equal(stops,1);
 }finally{env.restore();}
});
test('RFID lost library response is never repeated or reported as ready after release',async()=>{
 for(const missing of [0x20,0x21]){
  let starts=0,stops=0;
  const env=dom(async(_,op,p)=>{
   if(op===0x23)return catalogBytes();
   if(op===0x20)starts++;
   if(op===missing)throw Error('Lost library response');
   if(op===0x22){assert.equal(p.length,missing===0x20?0:4);stops++;return Uint8Array.of(0);}
   return ticket();
  });
  try{
   const done=showRfidNative(env.link),d=env.body.children[0],get=s=>d.querySelector('[data-'+s+']');
   await turn();get('prepare').onclick();await turn();
   assert.match(get('status').textContent,/unknown/i);assert.equal(get('prepare').disabled,true);
   get('prepare').onclick();await get('stop').onclick();await turn();
   assert.match(get('detail').textContent,/Check .*microSD/);
   assert.doesNotMatch(get('status').textContent,/ready/i);
   get('close').onclick();await done;
   assert.equal(starts,1);assert.equal(stops,1);
  }finally{env.restore();}
 }
});
test('RFID public configuration is explicit, reports failure and clears stale results',async()=>{
 let starts=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){starts++;assert.deepEqual([...p],[1,12,255,1,0,0,0,0,0,0,0,0]);return ticket();}
  assert.equal(op,0x21);
  if(starts===1)return reportFrame(12,'EM4305  Word 4\nReply parity  OK');
  const b=Uint8Array.from([...frame({stage:9,operation:12,record:false}),0,0]);
  b[8]=1;return b;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();assert.equal(starts,0);assert.match(d.innerHTML,/data-config/);
  $('protocol').value='0';$('hex').value='0102030405';$('name').value='A.rfid';
  $('confirm').checked=true;$('config').onclick();$('config').onclick();await turn();
  assert.equal(starts,1);assert.equal($('confirm').checked,false);
  assert.match($('detail').textContent,/Reply parity/);
  assert.equal($('hex').value,'0102030405');assert.equal($('name').value,'A.rfid');
  $('config').onclick();await turn();assert.equal(starts,2);
  assert.equal($('detail').textContent,'');assert.match($('status').textContent,/Protection state unknown/);
  $('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID signal reports keep a conflicting name and distinguish an LF output fault',async()=>{
 let starts=0,error=0x524601;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   starts++;assert.equal(p[1],10);assert.equal(p[2],254);
   assert.equal(new TextDecoder().decode(p.slice(12)),starts===4?'Next.txt':'Café.txt');
   return ticket();
  }
  assert.equal(op,0x21);
  if(!error)return reportFrame(10,'Signal  PSK\nWindow  2000 ms\nPulses  0\nNo pulses observed');
  const b=reportFrame(10,'');b[1]=9;new DataView(b.buffer).setInt32(8,error,true);return b;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('report-name').value='Café.txt';$('name').value='Prior.rfid';
  for(const [code,text] of [[0x524601,/Report name already in use/],[0x10d,/Check GPIO2/],[0x103,/microSD report destination/]]){
   error=code;$('psk').onclick();await turn();
   assert.match($('status').textContent,text);assert.equal($('detail').textContent,'');
   assert.equal($('report-name').value,'Café.txt');assert.equal($('psk').disabled,false);
   assert.equal($('name').value,'Prior.rfid');
   if(code!==0x524601)assert.doesNotMatch($('status').textContent,/already in use/);
  }
  assert.equal(starts,3);
  error=0;$('report-name').value='Next.txt';$('psk').onclick();await turn();
  assert.match($('detail').textContent,/Saved on microSD: \/rfid\/Next.txt/);
  assert.equal($('report-name').value,'');assert.equal($('name').value,'Prior.rfid');
  $('close').onclick();await done;assert.equal(starts,4);
 }finally{env.restore();}
});
test('RFID read filters and signal reports use bounded selectors, text and file types',()=>{
 for(const protocol of [253,254]){
  assert.equal(encodeRfidRequest({operation:'read',protocol},catalog)[2],protocol);
  const payload=encodeRfidRequest({operation:'signal',protocol,name:'Report.txt',timeout:2000},catalog);
  assert.equal(payload[1],10);assert.equal(payload[9],10);
  assert.throws(()=>encodeRfidRequest({operation:'signal',protocol,name:'Report.rfid'},catalog));
  assert.throws(()=>encodeRfidRequest({operation:'list',protocol},catalog));
 }
 for(const protocol of [0,26,255])assert.throws(()=>encodeRfidRequest({operation:'signal',protocol},catalog));
 for(const operation of [9,10,11,12]){
  const report='A\n'+'Z'.repeat(381),b=reportFrame(operation,report);
  assert.equal(parseRfidStatus(b,7,catalog).report,report);
  for(let n=0;n<b.length;n++)assert.throws(()=>parseRfidStatus(b.slice(0,n),7,catalog));
  for(const bad of ['',report+'1','A\x00','A\x7f'])assert.throws(()=>parseRfidStatus(reportFrame(operation,bad),7,catalog));
  b[1]=1;b[3]=1;assert.throws(()=>parseRfidStatus(b,7,catalog));
  b[24]=b[25]=0;assert.equal(parseRfidStatus(b.slice(0,26),7,catalog).report,'');
 }
});
test('RFID rename accepts full UTF-8 destinations and keeps the source separate from record data',()=>{
 const destination='á'.repeat(29)+'.rfid',name='A.rfid',operation='rename';
 const b=encodeRfidRequest({operation,name,destination},catalog);
 assert.deepEqual([...b.slice(8,12)],[63,6,0,0]);
 assert.equal(new TextDecoder().decode(b.subarray(12)),destination+name);
 for(const bad of ['','../file.rfid','wrong.txt',destination+'a'])assert.throws(()=>encodeRfidRequest({operation,name,destination:bad},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'edit',protocol:0,name,data:new Uint8Array(4)},catalog));
 assert.throws(()=>encodeRfidRequest({operation:'info',protocol:0,name,data:new Uint8Array(5)},catalog));
});
test('RFID invalid information and layout reports preserve the editor and clear stale text',async()=>{
 let operation,polls=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){operation=p[1];return ticket();}
  assert.equal(op,0x21);
  if(++polls===1)return reportFrame(operation,'Previous report');
  const failed=reportFrame(operation,'');
  failed[1]=9;
  new DataView(failed.buffer).setInt32(8,0x108,true);
  return failed;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();get('protocol').value='0';get('hex').value='0102030405';get('name').value='Animal.rfid';
  get('info').onclick();await turn();assert.match(get('detail').textContent,/Previous report/);
  for(const action of ['layout','info']){
   get(action).onclick();await turn();
   assert.match(get('status').textContent,/Failed.*No valid RFID report.*0x108/);
   assert.doesNotMatch(get('detail').textContent,/Previous report/);
   assert.equal(get('hex').value,'0102030405');assert.equal(get('name').value,'Animal.rfid');
   assert.equal(get('info').disabled,false);
  }
  assert.equal(polls,3);get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID dialog shows reports, clears stale file confirmations and acknowledges edits and renames',async()=>{
 const starts=[];let operation;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x25)return Uint8Array.of(1,0,...new TextEncoder().encode('Suggested.rfid'));
  if(op===0x20){starts.push(p);operation=p[1];return ticket();}
  assert.equal(op,0x21);
  return operation>=9?reportFrame(operation,'Report\nData'):frame({operation,record:false});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('protocol').value='0';$('hex').value='0102030405';$('name').value='A.rfid';
  $('edit').onclick();assert.equal(starts.length,0);
  $('edit-confirm').checked=true;$('hex').oninput();assert.equal($('edit-confirm').checked,false);
  $('edit-confirm').checked=true;$('edit').onclick();await turn();assert.equal(operation,8);
  assert.equal($('edit-confirm').checked,false);assert.match($('detail').textContent,/Updated A.rfid/);
  $('destination').value='B.rfid';$('rename').onclick();await turn();assert.equal(operation,7);
  assert.equal($('name').value,'B.rfid');assert.equal($('destination').value,'');
  $('destination').value='B.rfid';$('rename').onclick();await turn();
  assert.equal($('detail').textContent,'Filename unchanged. Existing file verified.');
  assert.equal($('name').value,'B.rfid');assert.equal($('destination').value,'');
  $('info').onclick();await turn();assert.equal(operation,9);
  assert.equal($('detail').textContent,'Reviewed file · /sdcard/rfid/B.rfid\nReport\nData');
  await $('suggest').onclick();
  assert.equal($('name').value,'Suggested.rfid');
  assert.equal($('detail').textContent,'');
  assert.doesNotMatch($('file-target').textContent,/B\.rfid/);
  $('info').onclick();await turn();assert.equal($('detail').textContent,'Report\nData');
  $('name').value='Other.rfid';$('name').oninput();
  assert.equal($('detail').textContent,'');
  $('info').onclick();await turn();assert.equal($('detail').textContent,'Report\nData');
  $('name').value='B.rfid';$('name').oninput();
  $('info').onclick();await turn();assert.match($('detail').textContent,/Reviewed file/);
  $('hex').oninput();assert.equal($('detail').textContent,'');
  $('info').onclick();await turn();assert.equal($('detail').textContent,'Report\nData');
  $('hex').value='';$('hex').oninput();
  $('layout').onclick();await turn();assert.equal(operation,11);assert.equal($('detail').textContent,'Report\nData');
  assert.equal(starts.at(-1).length,12);assert.equal(starts.at(-1)[8],0);
  assert.match(d.innerHTML,/data-layout/);assert.doesNotMatch($('status').textContent,/pulses/);
  $('report-name').value='Test.txt';$('psk').onclick();await turn();assert.equal(operation,10);
  assert.equal(starts.at(-1)[2],254);assert.match($('detail').textContent,/Test.txt/);
  $('close').onclick();await done;
 }finally{env.restore();}
});

test('RFID browser commits a selected filename with the loaded bytes and invalidates previous confirmations',async()=>{
 let operation,release;const starts=[];
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){operation=p[1];starts.push(operation);return ticket();}
  assert.equal(op,0x21);
  if(operation===5)return frame({operation,record:false,files:['New.rfid']});
  return new Promise(resolve=>release=resolve);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('list').onclick();await turn();
  $('protocol').value='0';$('hex').value='0102030405';$('name').value='Original.rfid';
  for(const field of ['edit-confirm','delete-confirm','confirm'])$(field).checked=true;
  const file=$('files').children[0];
  file.onclick();await turn();
  assert.equal($('name').value,'Original.rfid');
  for(const field of ['edit-confirm','delete-confirm','confirm'])assert.equal($(field).checked,false);
  const failed=frame({operation:4,stage:9,record:false});failed[8]=1;release(failed);await turn();
  assert.match($('status').textContent,/Failed/);assert.equal($('hex').value,'0102030405');
  assert.equal($('name').value,'Original.rfid');
  $('edit').onclick();$('delete').onclick();await turn();assert.deepEqual(starts,[5,4]);
  file.onclick();await turn();release(frame({operation:4}));await turn();
  assert.equal($('name').value,'New.rfid');assert.equal($('hex').value,'0000000000');
  $('delete-confirm').checked=true;$('delete-confirm').onchange();
  assert.equal($('delete-preview').textContent,'Last reviewed data · 00 00 00 00 00');
  $('delete-confirm').checked=false;$('delete-confirm').onchange();
  assert.ok($('delete-preview').hidden&&!$('delete-preview').textContent);
  $('read').onclick();await turn();release(frame());await turn();
  assert.equal($('name').value,'');
  $('close').onclick();assert.ok(!$('discard-panel').hidden);$('discard').onclick();await done;
 }finally{env.restore();}
});
test('RFID deletion preview uses only the open file editor and clears on edit or close',async()=>{
 const starts=[];
 const env=dom(async(_,op,p)=>{
  if(op===0x23){const c=catalogBytes();c[3]=8;return c;}
  if(op===0x20){starts.push(p[1]);return ticket();}
  assert.equal(op,0x21);
  const response=new Uint8Array(32);response.set(frame({operation:4}));
  response[21]=8;response.set([0,1,2,3,4,5,6,7],24);
  return response;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  const toggle=()=>{get('delete-confirm').checked=true;get('delete-confirm').onchange();};
  const preview=get('delete-preview');
  get('name').value='First.rfid';get('name').oninput();toggle();assert.ok(preview.hidden);
  get('load').onclick();await turn();assert.ok(preview.hidden);toggle();
  assert.equal(preview.textContent,'Last reviewed data · 00 01 02 03 04 05 06 ...');
  get('name').value='Second.rfid';get('name').oninput();toggle();
  assert.ok(preview.hidden&&!preview.textContent);
  get('name').value='First.rfid';get('name').oninput();toggle();assert.ok(!preview.hidden);
  get('hex').value='0000000000000000';get('hex').oninput();toggle();
  assert.ok(preview.hidden&&!preview.textContent);
  get('close').onclick();get('discard').onclick();await done;
  assert.ok(preview.hidden&&!preview.textContent);assert.deepEqual(starts,[4]);
 }finally{env.restore();}
});
test('RFID Stop while Rename finishes keeps its confirmed destination without a second poll',async()=>{
 let release,polls=0;const calls=[];
 const env=dom(async(_,op)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20)return ticket();
  assert.equal(op,0x21);
  if(polls++===0)return new Promise(resolve=>release=resolve);
  return frame({operation:7,record:false});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('name').value='A.rfid';$('destination').value='Confirmed.rfid';$('rename').onclick();
  await turn();$('destination').value='Later.rfid';
  const stop=$('stop').onclick();release(frame({operation:7,record:false}));await stop;
  assert.deepEqual(calls,[0x23,0x20,0x21]);assert.match($('status').textContent,/Completed/);
  assert.equal($('name').value,'Confirmed.rfid');assert.equal($('destination').value,'');
  assert.match($('detail').textContent,/Confirmed.rfid/);
  $('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID cancellation cannot carry a stale protocol, read indication or folder mask',()=>{
 for(let operation=0;operation<=16;operation++){
  const trailer=operation===13||operation===14?22:operation>=9&&operation<=12?2:0;
  const cancelled=new Uint8Array(24+trailer);
  cancelled.set(frame({operation,stage:8,record:false}));
  const options=operation===5?{folder:''}:operation===16?{folder:'',entry:'A'}:{};
  assert.equal(parseRfidStatus(cancelled,7,catalog,options).stage,8);
  for(const stale of [1,128,255]){
   cancelled[20]=stale;
   assert.throws(()=>parseRfidStatus(cancelled,7,catalog,options),/RFID/);
  }
 }
 const saved=frame({operation:3,record:false});
 saved[20]=1;
 assert.throws(()=>parseRfidStatus(saved,7,catalog),/RFID/);
});
test('RFID pages advance by the firmware UTF-8 byte order across page boundaries',async()=>{
 const names=['Z.rfid','á.rfid','\uE000.rfid','🌎.rfid'];
 const list=files=>frame({operation:5,record:false,files});
 assert.deepEqual(parseRfidStatus(list(names),7,catalog).files,names);
 assert.throws(()=>parseRfidStatus(list(names.slice(-2).reverse()),7,catalog));
 let response=list(['B.rfid']);
 const s=session(async(_,op)=>op===0x20?ticket():response);
 const query={operation:'list',name:'B.rfid'};
 await s.start(query);query.name='A.rfid';
 await assert.rejects(s.status(),/cursor/i);assert.equal(s.attempted,true);
 response=list(['A.rfid']);await assert.rejects(s.status(),/cursor/i);
 response=list(['C.rfid']);assert.deepEqual((await s.status()).files,['C.rfid']);s.dispose();
});
test('RFID status rejects impossible activity, cancellation and cleanup combinations',()=>{
 for(const [operation,stage] of [[4,2],[5,3],[2,2],[0,3],[3,4],[0,5]]){
  assert.throws(()=>parseRfidStatus(frame({stage,operation,record:false,active:true}),7,catalog));
 }
 for(const [stage,offset] of [[8,8],[2,12],[1,8],[3,8]]){
  const b=frame({stage,operation:stage===3?1:0,record:false,active:stage<7});
  b[offset]=1;assert.throws(()=>parseRfidStatus(b,7,catalog));
 }
 const premature=frame({stage:6,operation:4,active:true});premature[12]=1;
 assert.throws(()=>parseRfidStatus(premature,7,catalog),/Inconsistent RFID operation result/);
 const pending=frame({stage:6,operation:4,active:true,record:false});pending[12]=1;
 assert.equal(parseRfidStatus(pending,7,catalog).cleanupError,1);
});

test('RFID uncertain file change clears stale actions, identifies the unknown outcome and never retries',async()=>{
 for(const missing of ['start','poll']){
  const starts=[],stops=[];
  let operation;
  const env=dom(async(_,op,p)=>{
   if(op===0x23)return catalogBytes();
   if(op===0x20){
    operation=p[1];starts.push(operation);
    if(operation===6&&missing==='start')throw Error('Response lost');
    return ticket();
   }
   if(op===0x22){stops.push(p.length);return Uint8Array.of(0);}
   if(operation===5)return frame({operation,record:false,files:['Item.rfid']});
   throw Error('Response lost');
  });
  try{
   const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
   await turn();$('list').onclick();await turn();
   const old=$('files').children[0];$('name').value='Item.rfid';$('delete-confirm').checked=true;
   $('delete').onclick();await turn();
   assert.equal($('delete-confirm').checked,false);assert.equal($('delete').disabled,true);
   assert.match($('status').textContent,/Response lost/);
   await $('stop').onclick();
   assert.match($('status').textContent,/unknown/i);
   assert.match($('detail').textContent,/microSD/);
   assert.equal($('files').children.length,0);
   assert.equal($('list').disabled,false);assert.equal($('stop').disabled,true);
   old.onclick();$('delete').onclick();await turn();
   assert.deepEqual(starts,[5,6]);assert.deepEqual(stops,[missing==='start'?0:4]);
   $('close').onclick();await done;
  }finally{env.restore();}
 }
});
test('RFID does not commit a preview or display a page from a failed job',()=>{
 for(const [stage,active] of [[6,true],[8,false],[9,false]]){
  const pending=frame({operation:5,stage,active,record:false,files:['Pending.rfid']});
  if(stage===9)pending[8]=1;
  assert.throws(()=>parseRfidStatus(pending,7,catalog),/page/);
 }
});
test('RFID released operation cannot silently return to active or permit a new mutation',async()=>{
 let polls=0;
 const s=session(async(_,op)=>{
  if(op===0x20)return ticket();
  if(op===0x22)return Uint8Array.of(0);
  polls++;return frame({operation:5,stage:6,active:true,record:false});
 });
 await s.start({operation:'list'});
 await s.stop();
 await assert.rejects(s.status(),/active/i);
 assert.ok(s.attempted);
 await assert.rejects(s.start({operation:'delete',name:'A.rfid'}));
 await s.stop();assert.equal(polls,1);s.dispose();
});

test('RFID confirmed admission refusals leave the filename editable and do not trigger a cleanup command',async()=>{
 const starts=[];
 let deviceStatus;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  assert.equal(op,0x20);starts.push(p);
  throw Object.assign(Error('Refused'),{deviceStatus});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],$=s=>d.querySelector('[data-'+s+']');
  await turn();$('name').value='Café.rfid';$('destination').value='日本.rfid';
  for(const [code,reason] of [[3,/ASCII/],[1,/busy/i],[4,/invalid/i]]){
   deviceStatus=code;
   $('rename').onclick();await turn();
   assert.match($('status').textContent,reason);
   assert.doesNotMatch($('status').textContent,/unknown/i);
   assert.equal($('stop').disabled,true);assert.equal($('rename').disabled,false);
   assert.equal($('name').value,'Café.rfid');assert.equal($('destination').value,'日本.rfid');
  }
  $('close').onclick();await done;assert.equal(starts.length,3);
 }finally{env.restore();}
});

const tuneRequest={operation:'tune',hz:125000,duty:500};
function measurement({op=14,stage=2,windows=1,hz=op===14&&windows?125000:0,duty=op===14&&windows?500:0,measured=windows?125010:0,edges=windows?3:0}={}){
 const b=Uint8Array.from([...frame({stage,operation:op,active:stage<7,record:false}),
  ...new Uint8Array(20),...(stage===7?[4,0,68,111,110,101]:[0,0])]);
 const v=new DataView(b.buffer);
 v.setUint32(24,hz,true);v.setUint32(28,measured,true);v.setUint32(32,edges,true);
 v.setUint16(36,duty,true);v.setUint16(38,windows,true);b[40]=Number(op===13?measured>=80000&&measured<=200000:measured>=62500&&measured<=140000);
 return b;
}
test('RFID field detection and carrier tuning use separate bounded requests, never record data',()=>{
 const detect={operation:'detect'};
 assert.deepEqual([...encodeRfidRequest(detect,catalog)],[1,13,255,0,136,19,0,0,0,0,0,0]);
 assert.deepEqual([...encodeRfidRequest(tuneRequest,catalog)],[1,14,255,0,152,58,0,0,6,0,0,0,72,232,1,0,244,1]);
 for(const request of [detect,tuneRequest]){
  for(const extra of [{timeout:0},{timeout:99},{timeout:101},{timeout:120100},{name:'x.rfid'},
   {data:Uint8Array.of(1)},{destination:'out.rfid'},{target:1},{protocol:1},{protocol:254}]){
   assert.throws(()=>encodeRfidRequest({...request,...extra},catalog));
  }
 }
 for(const extra of [{hz:62499},{hz:140001},{hz:NaN},{hz:'125000'},{hz:undefined},{duty:99},{duty:901},{duty:101.1}]){
  assert.throws(()=>encodeRfidRequest({...tuneRequest,...extra},catalog));
  assert.throws(()=>encodeRfidRequest({...detect,...extra,duty:500},catalog));
 }
 for(const drive of [{hz:62500,duty:100},{hz:140000,duty:900}]){
  assert.equal(encodeRfidRequest({...tuneRequest,...drive,timeout:120000},catalog).length,18);
 }
});
function timerReply(request,hz=125000,duty=500,timerHz=125000,timerDuty=500,divider=640,high=128){
 const bytes=new Uint8Array(24),v=new DataView(bytes.buffer);
 bytes.set(request);
 v.setUint32(8,hz,true);v.setUint16(12,duty,true);v.setUint32(14,timerHz,true);
 v.setUint16(18,timerDuty,true);v.setUint16(20,divider,true);v.setUint16(22,high,true);
 return bytes;
}
test('RFID timer labels use ticks, four decimals and even rounding at exact halves',()=>{
 for(const invalid of [null,undefined,{}, {divider:0,high:128},{divider:570,high:128},
    {divider:1281,high:128},{divider:'640',high:128},{divider:641.2,high:128},
    {divider:640,high:25},{divider:640,high:231},{divider:640,high:129.3},{divider:640,high:NaN}])
  assert.throws(()=>formatRfidTimer(invalid),/Invalid RFID timer ticks/);
 for(let divider=571;divider<=1280;divider++)
  assert.deepEqual(formatRfidTimer({divider,high:128}),{hz:(80000000/divider).toFixed(4),dutyPercent:'50.0000'});
 // 25/64 percent per tick. The 16 exact half cases repeat every 64 ticks.
 const halves=['7812','3438','9062','4688','0312','5938','1562','7188',
               '2812','8438','4062','9688','5312','0938','6562','2188'];
 for(let high=26;high<=230;high++){
  const value=100*high/256;
  const dutyPercent=high%4===2?Math.floor(value)+'.'+halves[Math.floor(high%64/4)]:value.toFixed(4);
  assert.deepEqual(formatRfidTimer({divider:640,high}),{hz:'125000.0000',dutyPercent});
 }
});
test('RFID timer preview checks target, matching echo and exact LEDC conversion without a ticket',async()=>{
 let calls=0,reply;
 const s=session(async(category,op,p)=>{
  calls++;assert.equal(category,0x13);assert.equal(op,0x26);assert.equal(p.length,8);
  if(reply)return reply(p);
  return timerReply(p);
 });
 const normal={hz:125000,duty:500},ticks={divider:640,high:128};
 for(const invalid of [{...normal,hz:62499},{...normal,duty:901},{hz:125000},{duty:500},
    {...ticks,divider:1281},{...ticks,divider:570},{...ticks,divider:640.1},
    {...ticks,high:25},{...ticks,high:231},{...ticks,high:'128'},ticks.high,{}, {...normal,...ticks}])
  await assert.rejects(s.previewTimer(invalid));
 assert.equal(calls,0);
 const ok={...normal,...ticks,timerHz:125000,timerDuty:500};
 for(const query of [normal,ticks]){
  reply=null;assert.deepEqual(await s.previewTimer(query),ok);
  for(let i=0;i<24;i++){
   reply=p=>timerReply(p).slice(0,i);await assert.rejects(s.previewTimer(query),/Incomplete/);
   reply=p=>{const b=timerReply(p);b[i]^=1;return b;};await assert.rejects(s.previewTimer(query),/Invalid/);
  }
  reply=p=>Uint8Array.of(...timerReply(p),0);await assert.rejects(s.previewTimer(query),/Invalid/);
  reply=p=>timerReply(p,125000,504,125000,504,640,129);await assert.rejects(s.previewTimer(query),/Invalid/);
 }
 reply=p=>timerReply(p,140000,898,140105,898,571,230);
 assert.equal((await s.previewTimer({divider:571,high:230})).timerHz,140105);
 for(const status of [3,4]){
  reply=()=>{throw Object.assign(Error('rejected'),{deviceStatus:status});};
  const before=calls;
  await assert.rejects(s.previewTimer(normal),/unavailable/);assert.equal(calls,before+1);
 }
 assert.ok(!s.attempted&&!s.pending&&!s.ticket);s.dispose();
});
test('RFID timer dialog fills only the requested controls and ignores stale, rejected and disconnected previews',async()=>{
 const calls=[];let mode='ready',late;
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  assert.equal(op,0x26);
  if(mode==='fail')throw Error('Device busy');
  const reply=p[1]?timerReply(p,140000,898,140105,898,571,230):timerReply(p);
  if(mode==='late')return new Promise(resolve=>late=()=>resolve(reply));
  return reply;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('hz').value='125000';get('duty').value='500';
  await get('preview-drive').onclick();
  assert.equal(get('divider').value,'640');assert.equal(get('high').value,'128');
  assert.equal(get('timer-result').textContent,'Estimate · 125000.0000 Hz · 50.0000% duty. Output unchanged.');
  get('divider').value='571';get('divider').oninput();assert.equal(get('timer-result').textContent,'');
  get('high').value='230';
  mode='fail';await get('preview-ticks').onclick();assert.match(get('timer-result').textContent,/busy/);
  assert.equal(get('hz').value,'125000');assert.equal(get('duty').value,'500');
  mode='late';const first=get('preview-ticks').onclick();await turn();
  assert.ok(get('tune').disabled&&get('hz').disabled&&get('preview-drive').disabled);
  get('tune').onclick();get('preview-ticks').onclick();get('hz').value='126000';get('hz').oninput();
  late();await first;assert.equal(get('hz').value,'126000');assert.equal(get('timer-result').textContent,'');
  mode='ready';await get('preview-ticks').onclick();
  assert.equal(get('hz').value,'140000');assert.equal(get('duty').value,'898');
  assert.equal(get('timer-result').textContent,'Estimate · 140105.0788 Hz · 89.8438% duty. Target filled. Output unchanged.');
  assert.ok(!get('tune').disabled&&get('adjust').disabled);
  mode='late';get('duty').value='100';const last=get('preview-ticks').onclick();await turn();
  env.link.dispatchEvent(new Event('disconnected'));late();await last;await done;
  assert.equal(get('duty').value,'100');assert.equal(get('timer-result').textContent,'');
  assert.deepEqual(calls,[0x23,0x26,0x26,0x26,0x26,0x26]);
 }finally{env.restore();}
});
test('RFID timer previews retire during Stop and never apply an adjustment implicitly',async()=>{
 let finish,stopped=false;const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20)return ticket();
  if(op===0x21)return measurement({op:14,stage:stopped?8:2});
  if(op===0x26)return new Promise(resolve=>finish=()=>resolve(timerReply(p)));
  assert.equal(op,0x22);stopped=true;return Uint8Array.of(0);
 });
 try{
  const done=showRfidNative(env.link),dialog=env.body.children[0],get=n=>dialog.querySelector('[data-'+n+']');
  await turn();get('hz').value='125000';get('duty').value='500';
  get('tune').onclick();await turn();assert.ok(!get('preview-drive').disabled);
  const preview=get('preview-drive').onclick();await turn();
  assert.ok(get('adjust').disabled&&!get('stop').disabled);
  get('adjust').onclick();const stop=get('stop').onclick();finish();
  await Promise.all([preview,stop]);assert.equal(get('divider').value,'');
  assert.equal(get('timer-result').textContent,'');assert.match(get('status').textContent,/Cancelled/);
  get('close').onclick();await done;
  assert.deepEqual(calls,[0x23,0x20,0x21,0x26,0x22,0x21]);
 }finally{env.restore();}
});
test('RFID live read flags accept legacy zero and one phase with independent indications',()=>{
 const b=frame({stage:2,active:true,record:false});
 for(let value=0;value<=255;value++){
  b[20]=value;
  if(!value||(value<32&&[1,2].includes(value&3)))assert.equal(parseRfidStatus(b,7,catalog).readFlags,value);
  else assert.throws(()=>parseRfidStatus(b,7,catalog));
 }
});
test('RFID field telemetry rejects truncation, inconsistent settings and stale samples',()=>{
 for(const op of [13,14]){
  const sample=measurement({op,stage:7});
  for(let n=0;n<sample.length;n++)assert.throws(()=>parseRfidStatus(sample.slice(0,n),7,catalog));
  const state=parseRfidStatus(sample,7,catalog);
  assert.equal(state.report,'Done');assert.equal(state.record,null);
  assert.deepEqual(state.field,{hz:op===14?125000:0,duty:op===14?500:0,measured:125010,edges:3,windows:1,present:true});
  assert.equal(parseRfidStatus(measurement({op,windows:0}),7,catalog).field.windows,0);
  const limits=op===13?[[62500,false],[79999,false],[80000,true],[170000,true],[200000,true],[200001,false]]:
                        [[62499,false],[62500,true],[140000,true],[140001,false],[170000,false]];
  for(const [measured,present] of limits){
   const packet=measurement({op,measured});
   assert.equal(parseRfidStatus(packet,7,catalog).field.present,present);
   packet[40]^=1;assert.throws(()=>parseRfidStatus(packet,7,catalog),/field sample/);
  }
  for(const index of [16,20,22,23,40,41,42,43]){
   const bad=sample.slice();bad[index]=2;assert.throws(()=>parseRfidStatus(bad,7,catalog));
  }
  for(const extra of [{stage:1},{windows:1201},{windows:0,edges:1},{windows:0,measured:1},{windows:0,stage:7},{duty:12},{hz:1}]){
   assert.throws(()=>parseRfidStatus(measurement({op,...extra}),7,catalog));
  }
 }
});
test('RFID adjustment is ticket bound, acknowledged once and confirmed by another poll',async()=>{
 const calls=[];
 const s=session(async(_,op,p)=>{
  calls.push(op);
  if(op===0x20)return ticket();
  if(op===0x21)return measurement();
  if(op===0x22)return Uint8Array.of(0);
  assert.equal(op,0x24);assert.deepEqual([...p],[7,0,0,0,8,226,1,0,200,1]);return ticket();
 });
 const next={hz:123400,duty:456};
 await assert.rejects(s.adjust(next));await s.start(tuneRequest);await assert.rejects(s.adjust(next));
 await s.status();await assert.rejects(s.adjust({hz:0,duty:500}));
 const first=s.adjust(next);await assert.rejects(s.adjust(next));await first;
 await assert.rejects(s.adjust(next));await s.status();
 const queued=s.adjust(next),stop=s.stop();
 await assert.rejects(queued);await stop;await assert.rejects(s.adjust(next));
 assert.deepEqual(calls,[0x20,0x21,0x24,0x21,0x22]);
 s.dispose();
});
test('RFID tuning discards stale permission after a failed or inconsistent poll',async()=>{
 for(const issue of ['timeout','short','stale','excess']){
  let polls=0;
  const calls=[];
  const s=session(async(_,op)=>{
   calls.push(op);
   if(op===0x20||op===0x24)return ticket();
   assert.equal(op,0x21);
   if(++polls!==2)return measurement();
   if(issue==='timeout')throw Error('Timeout');
   if(issue==='short')return new Uint8Array(3);
   if(issue==='stale')return measurement({op:13});
   return measurement({windows:2});
  });
  await s.start({...tuneRequest,timeout:100});await s.status();
  assert.ok(s.canAdjust);
  const poll=s.status(),queued=s.adjust(tuneRequest);
  await assert.rejects(poll);await assert.rejects(queued);
  assert.ok(!s.canAdjust);await assert.rejects(s.adjust(tuneRequest));
  await s.status();await s.adjust(tuneRequest);
  assert.deepEqual(calls,[0x20,0x21,0x21,0x21,0x24]);s.dispose();
 }
});
test('RFID adjustment never retries on disconnect, malformed ACK or transport uncertainty',async()=>{
 for(const issue of ['lost','wrong','short','timeout']){
  let sent=0;
  const s=session(async(_,op)=>{
   if(op===0x20)return ticket();
   if(op===0x21)return measurement();
   assert.equal(op,0x24);sent++;
   if(issue==='lost'){s.link.dispatchEvent(new Event('disconnected'));return ticket();}
   if(issue==='wrong')return Uint8Array.of(8,0,0,0);
   if(issue==='short')return Uint8Array.of(7);
   throw Error('Timeout');
  });
  await s.start(tuneRequest);await s.status();
  await assert.rejects(s.adjust(tuneRequest));await assert.rejects(s.adjust(tuneRequest));
  assert.equal(sent,1);s.dispose();
 }
 const s=session(async(_,op)=>op===0x20?ticket():measurement({windows:2}));
 await s.start({...tuneRequest,timeout:100});await assert.rejects(s.status(),/duration/);
 await assert.rejects(s.adjust(tuneRequest));s.dispose();
});
test('RFID dialog reports a high idle output on detection and tuning without resubmitting',async()=>{
 const calls=[];let operation;
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20){operation=p[1];return ticket();}
  assert.equal(op,0x21);
  const failed=measurement({op:operation,stage:9,windows:0});
  new DataView(failed.buffer).setUint32(8,0x10d,true);
  return failed;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();get('hz').value='125000';get('duty').value='500';
  for(const [name,id] of [['detect',13],['tune',14]]){
   get(name).onclick();await turn();assert.equal(operation,id);
   assert.match(get('status').textContent,/LF output high.*Check GPIO2 and GPIO11/);
   assert.doesNotMatch(get('status').textContent,/Name already in use/);
   assert.equal(get('detail').textContent,'');assert.ok(get('adjust').disabled&&!get('tune').disabled);
  }
  get('close').onclick();await done;
  assert.deepEqual(calls,[0x23,0x20,0x21,0x20,0x21]);
 }finally{env.restore();}
});
test('RFID dialog never treats a repeated sample as confirmation on earlier firmware',async()=>{
 const original=globalThis.setTimeout;
 let refresh,stopped=false,windows=1;
 const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20||op===0x24)return ticket();
  if(op===0x26)return timerReply(p);
  if(op===0x22){stopped=true;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  return measurement({stage:stopped?8:2,windows});
 });
 try{
  globalThis.setTimeout=callback=>{refresh=callback;};
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();get('hz').value='125000';get('duty').value='500';
  await get('preview-drive').onclick();
  get('tune').onclick();await turn();
  await get('preview-drive').onclick();
  await get('adjust').onclick();
  assert.match(get('adjust-status').textContent,/Waiting/);
  refresh();await turn();
  assert.match(get('adjust-status').textContent,/Waiting/);
  assert.equal(get('timer-result').textContent,'');
  windows++;refresh();await turn();
  assert.match(get('adjust-status').textContent,/Sample matches.*cannot verify adjustment timing/);
  await get('stop').onclick();get('close').onclick();await done;
  assert.deepEqual(calls,[0x23,0x26,0x20,0x21,0x26,0x24,0x21,0x21,0x22,0x21]);
 }finally{globalThis.setTimeout=original;env.restore();}
});
test('RFID dialog separates detection, tuning, pending adjustment and measured feedback',async()=>{
 const calls=[];let operation=0,stopped=false;
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20){operation=p[1];return ticket();}
  if(op===0x24){assert.equal(p[8],200);return ticket();}
  if(op===0x22){stopped=true;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  return measurement({op:operation,stage:operation===13?7:stopped?8:2});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();assert.ok(get('adjust').disabled);assert.match(d.innerHTML,/Detection is passive/);
  get('detect').onclick();await turn();assert.equal(operation,13);assert.equal(get('detail').textContent,'Done');
  get('hz').value='125000';get('duty').value='500';get('tune').onclick();await turn();
  assert.equal(operation,14);assert.ok(get('tune').disabled);assert.ok(!get('adjust').disabled);
  assert.match(get('detail').textContent,/125010 Hz/);assert.match(get('detail').textContent,/50.0%/);
  get('hz').value='123400';get('duty').value='456';
  await Promise.all([get('adjust').onclick(),get('adjust').onclick()]);
  assert.match(get('adjust-status').textContent,/Waiting/);assert.ok(get('adjust').disabled);
  assert.match(get('detail').textContent,/125000 Hz/);
  await get('stop').onclick();
  assert.equal(get('detail').textContent,'');assert.ok(get('adjust').disabled);
  assert.match(get('status').textContent,/Cancelled/);
  get('close').onclick();await done;
  assert.deepEqual(calls,[0x23,0x20,0x21,0x20,0x21,0x24,0x22,0x21]);
 }finally{env.restore();}
});

test('RFID protocol-only name suggestion validates reply and never submits an operation',async()=>{
 const name='P00_00112233.rfid',make=(v,id,value)=>Uint8Array.of(v,id,...new TextEncoder().encode(value));
 const calls=[];
 const replies=[make(1,0,name),make(2,0,name),make(1,1,name),make(1,0,'../x.rfid'),make(1,0,''),
  make(1,0,'A'.repeat(60)+'.rfid'),Uint8Array.of(1,0,255),make(1,0,'x.txt')];
 const s=session(async(_,op,p)=>{calls.push(op);assert.deepEqual([...p],[1,0]);return replies.shift();});
 for(const protocol of [255,253,-1,26,0.1,'0'])await assert.rejects(s.suggestName(protocol));
 assert.equal(calls.length,0);assert.equal(await s.suggestName(0),name);
 while(replies.length)await assert.rejects(s.suggestName(0));
 assert.ok(calls.every(op=>op===0x25));assert.ok(!s.attempted&&!s.ticket);s.dispose();
});
test('RFID styled suggestions validate the echoed header and never downgrade a rejected style',async()=>{
 const calls=[];
 let response;
 const s=session(async(_,op,p)=>{
  assert.equal(op,0x25);calls.push([...p]);
  if(response instanceof Error)throw response;
  return response;
 });
 for(const style of [-1,5,255,1.5,NaN,'2',null])await assert.rejects(s.suggestName(0,style),/style/);
 assert.equal(calls.length,0);
 const name=new TextEncoder().encode('Office.rfid');
 for(let style=1;style<=4;style++){
  response=Uint8Array.of(2,0,style,...name);
  assert.equal(await s.suggestName(0,style),'Office.rfid');
  assert.deepEqual(calls.at(-1),[2,0,style]);
 }
 for(const bad of [[1,0,...name],[2,1,2,...name],[2,0,1,...name],[2,0,2],
                   [2,0,2,...Array(64).fill(65)],[2,0,2,255],[2,0,2,47,...name]]){
  response=Uint8Array.from(bad);await assert.rejects(s.suggestName(0,2));
 }
 for(const status of [1,2,3,4]){
  const count=calls.length;response=Object.assign(new Error('other'),{deviceStatus:status});
  await assert.rejects(s.suggestName(0,1),status===1?/clock/:status===2?/other/:/name style/);
  assert.equal(calls.length,count+1);
 }
 assert.ok(!s.attempted&&!s.ticket);s.dispose();
});
test('RFID name style is scoped to the dialog and a failed date leaves edits intact',async()=>{
 let late,mode='busy';
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  assert.equal(op,0x25);
  if(mode==='busy'){
   assert.deepEqual([...p],[2,0,1]);throw Object.assign(new Error('busy'),{deviceStatus:1});
  }
  assert.deepEqual([...p],[2,0,4]);
  const reply=Uint8Array.of(...p,...new TextEncoder().encode('Round-wave_P00.rfid'));
  if(mode==='late')return new Promise(resolve=>late=()=>resolve(reply));
  return reply;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='0';get('name').value='Original.rfid';
  const style=get('name-style');assert.equal(style.value,'0');assert.equal(style.children.length,5);
  style.value='1';await get('suggest').onclick();assert.match(get('status').textContent,/clock/);
  assert.equal(get('name').value,'Original.rfid');
  mode='late';style.value='4';const request=get('suggest').onclick();await turn();
  assert.ok(style.disabled);style.value='0';late();await request;
  assert.equal(get('name').value,'Original.rfid');assert.ok(!style.disabled);
  mode='ready';style.value='4';await get('suggest').onclick();
  assert.equal(get('name').value,'Round-wave_P00.rfid');
  get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID filename dialog clears confirmations, preserves failed edits and ignores late results',async()=>{
 let resolveName;
 const env=dom(async(_,op)=>{
  if(op===0x23)return catalogBytes();
  assert.equal(op,0x25);return new Promise(resolve=>resolveName=resolve);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();get('protocol').value='255';get('name').value='Keep.rfid';
  await get('suggest').onclick();assert.equal(get('name').value,'Keep.rfid');
  assert.match(get('status').textContent,/Choose a protocol/);
  get('protocol').value='0';get('delete-confirm').checked=true;
  const pending=get('suggest').onclick();await turn();assert.ok(get('save').disabled);
  resolveName(Uint8Array.of(1,0,...new TextEncoder().encode('New.rfid')));await pending;
  assert.equal(get('name').value,'New.rfid');assert.ok(!get('delete-confirm').checked);
  assert.match(get('status').textContent,/Suggested name only/);
  const assignments=[];let visible=get('name').value;
  Object.defineProperty(get('name'),'value',{get:()=>visible,set:value=>{assignments.push(value);visible=value;}});
  get('suggest').onclick();await turn();get('close').onclick();
  assert.equal(get('name').value,'New.rfid');
  resolveName(Uint8Array.of(1,0,...new TextEncoder().encode('Late.rfid')));await done;
  assert.deepEqual(assignments,['']);assert.equal(get('name').value,'');
 }finally{env.restore();}
});

function activityFrame({stage=2,flags=17,signals=2,ask=2,psk=1,candidates=1,mode=1}={}){
 const b=Uint8Array.from([...frame({operation:0,stage,record:stage===7,active:stage<7}),
   0,0,0,0,ask,psk,candidates,mode]);
 const v=new DataView(b.buffer);
 b[0]=2;
 if(stage===2)b[20]=flags;
 v.setUint32(16,1024,true);
 v.setUint32(b.length-8,signals,true);
 return b;
}
function briefFrame(base,brief=''){
 const payload=new TextEncoder().encode(brief);
 return Uint8Array.of(3,...base.subarray(1),payload.length,...payload);
}
function eventFrame(base,events,count=events.length){
 const frame=Uint8Array.of(4,...base.subarray(1),0,0,0,0,...events.slice(-8));
 new DataView(frame.buffer).setUint32(base.length,count,true);
 return frame;
}
function displayFrame(base,version=7){
 return Uint8Array.of(version,...base.subarray(1));
}
function fileFrame(base,code=0,line=0){
 return Uint8Array.of(9,...base.subarray(1),code,line&255,line>>8);
}
function failedFile(operation,code,line,error=code<4?0x106:0x108){
 const base=frame({operation,stage:9,record:false});
 new DataView(base.buffer).setInt32(8,error,true);
 return fileFrame(operation===4?briefFrame(base):base,code,line);
}
function completedEvents(){
 return eventFrame(briefFrame(activityFrame({stage:7}),'Variant  EM4100/64'),[1,3,4,2,1,3,5,6,4,7]);
}
const activityCatalog=()=>Uint8Array.from([2,26,...catalog.flatMap(e=>[e.id,e.size,1,3,...new TextEncoder().encode(e.name),0])]);
const timerRequest={...tuneRequest,hz:123400,duty:456};
function timerFrame({hz=123400,duty=456,windows=1,timerHz=123457,timerDuty=457,...options}={}){
 const v1=measurement({hz:windows?hz:0,duty:windows?duty:0,windows,...options});
 const b=new Uint8Array(v1.length+6),v=new DataView(b.buffer);
 b.set(v1.subarray(0,44));b[0]=2;
 v.setUint32(44,windows?timerHz:0,true);v.setUint16(48,windows?timerDuty:0,true);
 b.set(v1.subarray(44),50);
 return b;
}
function tuneProgressFrame({first=0,...options}={}){
 const b=timerFrame(options);
 b[0]=6;
 new DataView(b.buffer).setUint16(42,first,true);
 return b;
}
test('RFID Tune v6 preserves timer, report and sample while bounding the adjustment window',()=>{
 const parse=b=>parseRfidStatus(b,7,catalog,{timerFeedback:true,tuneProgress:true});
 const data=tuneProgressFrame({first:2,windows:1,stage:7});
 for(let length=0;length<data.length;length++)assert.throws(()=>parse(data.slice(0,length)));
 assert.throws(()=>parse(Uint8Array.of(...data,0)));
 assert.throws(()=>parse(timerFrame()));
 assert.throws(()=>parseRfidStatus(data,7,catalog,{timerFeedback:true}));
 assert.throws(()=>parseRfidStatus(data,7,catalog,{tuneProgress:true}));
 assert.throws(()=>parse(tuneProgressFrame({op:13})));
 const legacy=data.slice();legacy[0]=2;
 assert.throws(()=>parseRfidStatus(legacy,7,catalog,{timerFeedback:true}));
 const reserved=data.slice();reserved[41]=1;assert.throws(()=>parse(reserved));
 const status=parse(data);
 assert.equal(status.adjustmentWindow,2);assert.equal(status.report,'Done');
 assert.deepEqual(status.field,parse(tuneProgressFrame({first:0})).field);
 for(const invalid of [{first:1},{first:4},{first:65535},{first:1201,windows:1200},{stage:7,first:3,windows:1},
                       {stage:1,windows:0,first:2},{windows:0,first:3}]){
  assert.throws(()=>parse(tuneProgressFrame(invalid)),/adjustment window/);
 }
 for(const [first,windows] of [[2,0],[2,2],[3,1],[1200,1200],[1200,1198],[256,256]]){
  assert.equal(parse(tuneProgressFrame({first,windows})).adjustmentWindow,first);
 }
});
test('RFID Tune negotiates v6 only on Tune and falls back on explicit first-poll refusal',async()=>{
 for(const fallback of [1,2,6]){
  const calls=[];
  let reject=false;
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   calls.push([op,op===0x21?p[4]??1:0]);
   if(op===0x20)return ticket();
   if(op===0x22)return Uint8Array.of(0);
   assert.equal(op,0x21);
   if((p[4]??1)>fallback||reject)throw Object.assign(Error('refused'),{deviceStatus:p[4]===6?4:3});
   return fallback===1?measurement():fallback===2?timerFrame():tuneProgressFrame();
  }),{tuneProgress:true,animalSummary:true});
  s.catalog=parseRfidCatalog(activityCatalog());await s.start(fallback===1?tuneRequest:timerRequest);
  const current=await s.status();assert.equal(current.adjustmentWindow,fallback===6?0:undefined);
  reject=true;await assert.rejects(s.status(),/refused/);assert.ok(!s.canAdjust);
  assert.deepEqual(calls,[[32,0],[33,6],...(fallback<6?[[33,2]]:[]),...(fallback===1?[[33,1]]:[]),[33,fallback]]);
  await s.stop();s.dispose();
 }
});
test('RFID Tune rejects a valid sample for another target before any adjustment on all poll versions',async()=>{
 for(const version of [1,2,6]){
  let state,starts=0;
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20){starts++;return ticket();}
   if(op===0x22)return Uint8Array.of(0);
   assert.equal(op,0x21);assert.equal(p[4]??1,version);return state;
  }),{tuneProgress:version===6});
  s.catalog=version===1?catalog:parseRfidCatalog(activityCatalog());
  const sample=version===6?tuneProgressFrame:version===2?timerFrame:measurement;
  const initial={...tuneRequest};
  await s.start(initial);
  Object.assign(initial,timerRequest);
  for(const windows of [1,2]){
   for(const stage of [2,7]){
    state=sample({stage,windows,hz:123400,duty:456,timerHz:123457,timerDuty:457});
    await assert.rejects(s.status(),/target/);
    assert.ok(s.attempted&&!s.canAdjust&&!s.lastField);
   }
  }
  state=sample({stage:7,windows:2,hz:125000,duty:500,timerHz:125000,timerDuty:500});
  assert.equal((await s.status()).field.hz,125000);
  assert.equal(starts,1);assert.ok(!s.attempted);s.dispose();
 }
});
test('RFID Tune v6 rejects a change in the sample already selected and permits coalesced changes',async()=>{
 let state=tuneProgressFrame({windows:0}),changes=0;
 const s=new RfidSession(linkWith(async(_,op)=>{
  if(op===0x20)return ticket();
  if(op===0x24){changes++;return ticket();}
  assert.equal(op,0x21);return state;
 }),{tuneProgress:true});
 s.catalog=parseRfidCatalog(activityCatalog());
 await s.start(timerRequest);await s.status();await s.adjust(tuneRequest);
 const changed={hz:125000,duty:500,timerHz:125000,timerDuty:500};
 state=tuneProgressFrame({...changed,windows:1,first:2});
 await assert.rejects(s.status(),/target/);
 state=tuneProgressFrame({windows:1,first:2});await s.status();
 state=tuneProgressFrame({...changed,windows:2,first:2});await s.status();
 await s.adjust(timerRequest);
 state=tuneProgressFrame({windows:3,first:4});await assert.rejects(s.status(),/target/);
 state=tuneProgressFrame({...changed,windows:3,first:4});await s.status();
 await s.adjust(tuneRequest);
 state=tuneProgressFrame({...changed,windows:4,first:4});await s.status();
 await s.adjust(timerRequest);
 state=tuneProgressFrame({...changed,windows:4,first:5});await s.status();
 await s.adjust(tuneRequest);
 state=tuneProgressFrame({windows:5,first:6});await s.status();
 state=tuneProgressFrame({...changed,windows:6,first:6,stage:7});
 assert.equal((await s.status()).stage,7);assert.equal(changes,5);
 s.dispose();
});
test('RFID Tune rejects unsolicited, regressing, late or inconsistent adjustment markers',async()=>{
 let reply=tuneProgressFrame(),sent=0;
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20)return ticket();
  if(op===0x24){sent++;return ticket();}
  if(op===0x22)return Uint8Array.of(0);
  assert.deepEqual([...p],[7,0,0,0,6]);return reply;
 }),{tuneProgress:true});
 s.catalog=parseRfidCatalog(activityCatalog());
 await s.start({...timerRequest,timeout:400});
 reply=tuneProgressFrame({first:2});await assert.rejects(s.status(),/adjustment history/);
 reply=tuneProgressFrame();await s.status();await s.adjust({hz:123400,duty:456});
 await assert.rejects(s.status(),/adjustment history/);assert.ok(!s.canAdjust);
 reply=tuneProgressFrame({first:3});await s.status();
 for(const invalid of [{first:2},{first:4,windows:2},
    {first:3,windows:3,hz:123401},{first:3,windows:3,duty:457}]){
  reply=tuneProgressFrame(invalid);
  await assert.rejects(s.status(),/adjustment history/);assert.ok(!s.canAdjust);
 }
 reply=tuneProgressFrame({first:3,windows:3});await s.status();
 await s.adjust({hz:123400,duty:456});
 await assert.rejects(s.status(),/adjustment history/);
 reply=tuneProgressFrame({first:5,windows:3});await assert.rejects(s.status(),/adjustment history/);
 reply=tuneProgressFrame({first:4,windows:3,stage:7});
 assert.equal((await s.status()).adjustmentWindow,4);assert.equal(sent,2);
 await s.start(timerRequest);reply=tuneProgressFrame();assert.equal((await s.status()).adjustmentWindow,0);
 await s.stop();s.dispose();
});
test('RFID Tune v6 leaves a lost acknowledgement uncertain and never replays an adjustment',async()=>{
 for(const outcome of ['lost','busy','wrong']){
  let sent=0,reply=tuneProgressFrame();
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20)return ticket();
   if(op===0x22)return Uint8Array.of(0);
   if(op===0x24){
    sent++;
    if(outcome==='busy')throw Object.assign(Error('busy'),{deviceStatus:1});
    if(outcome==='wrong')return Uint8Array.of(8,0,0,0);
    throw Error('timeout');
   }
   assert.deepEqual([...p],[7,0,0,0,6]);return reply;
  }),{tuneProgress:true});
  s.catalog=parseRfidCatalog(activityCatalog());
  await s.start({...timerRequest,timeout:300});
  await s.status();await assert.rejects(s.adjust(tuneRequest));assert.ok(!s.canAdjust);
  await assert.rejects(s.adjust(tuneRequest));
  reply=tuneProgressFrame({first:outcome==='busy'?0:3,windows:2});
  await s.status();assert.ok(s.canAdjust&&!s.adjustment.accepted);
  reply=tuneProgressFrame({first:outcome==='busy'?0:3,windows:3,stage:8});
  await s.status();assert.equal(sent,1);assert.ok(!s.canAdjust);
  await s.start({...tuneRequest,timeout:100});reply=tuneProgressFrame({windows:0});
  await s.status();assert.ok(!s.canAdjust);await assert.rejects(s.adjust(tuneRequest));
  assert.equal(sent,1);await s.stop();s.dispose();
 }
});
test('RFID dialog requires a window selected after acceptance even when the target stays equal',async()=>{
 const original=globalThis.setTimeout;
 let refresh,reply=tuneProgressFrame(),sent=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20)return ticket();
  if(op===0x24){sent++;return ticket();}
  if(op===0x26)return timerReply(p,123400,456,123457,457,648,117);
  assert.equal(op,0x21);assert.equal(p[4],6);return reply;
 });
 try{
  globalThis.setTimeout=callback=>{refresh=callback;};
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('hz').value='123400';get('duty').value='456';
  await get('preview-drive').onclick();assert.match(get('timer-result').textContent,/123456[.]7901/);
  get('tune').onclick();await turn();assert.equal(get('timer-result').textContent,'');
  await get('adjust').onclick();assert.match(get('adjust-status').textContent,/Waiting/);
  for(const windows of [1,2,3]){
   reply=tuneProgressFrame({windows,first:3});
   refresh();await turn();
   assert.match(get('adjust-status').textContent,windows<3?/Waiting/:/confirmed · 123400 Hz/);
  }
  await get('adjust').onclick();
  reply=tuneProgressFrame({windows:4,first:5,stage:7});refresh();await turn();
  assert.equal(get('adjust-status').textContent,'Last sample · 123400 Hz · 45.6%.');
  assert.match(get('status').textContent,/Last adjustment not sampled/);
  assert.equal(sent,2);assert.equal(get('detail').textContent,'Done');
  get('close').onclick();await done;
 }finally{globalThis.setTimeout=original;env.restore();}
});
test('RFID measurements retire live feedback on a bad poll or failed release and keep Stop available',async()=>{
 for(const source of ['field','pending','confirmed']){
  const original=globalThis.setTimeout;
  let refresh,failPoll=false,stops=0,starts=0,changes=0;
  const passive=source==='field';
  const env=dom(async(_,op)=>{
   if(op===0x23)return activityCatalog();
   if(op===0x20){starts++;return ticket();}
   if(op===0x24){changes++;return ticket();}
   if(op===0x22){
    if(++stops<3)throw Error('Release still pending.');
    return Uint8Array.of(0);
   }
   assert.equal(op,0x21);
   if(failPoll&&stops<3){
    if(passive)throw Error('Sample unavailable.');
    return tuneProgressFrame({windows:3,first:2,timerDuty:456});
   }
   const stage=stops===3?8:2;
   if(passive)return measurement({op:13,stage});
   return tuneProgressFrame({first:changes?2:0,windows:changes?2:1,stage});
  });
  try{
   globalThis.setTimeout=cb=>{refresh=cb;};
   const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
   await turn();get('hz').value='123400';get('duty').value='456';
   get(passive?'detect':'tune').onclick();await turn();
   assert.match(get('detail').textContent,/125010 Hz/);
   if(!passive){
    await get('adjust').onclick();
    if(source==='confirmed'){refresh();await turn();}
    assert.match(get('adjust-status').textContent,source==='confirmed'?/confirmed/:/Waiting/);
   }
   failPoll=true;
   for(const step of ['poll','stop','close']){
    get('feedback').scrollTop=85;
    if(step==='poll')refresh();else get(step).onclick();
    await turn();
    assert.match(get('status').textContent,/Result unknown.*Use Stop/);
    assert.match(get('status').textContent,step!=='poll'?/Release still pending/:
     passive?/Sample unavailable/:/timer feedback/);
    assert.equal(get('detail').textContent,'');assert.equal(get('adjust-status').textContent,'');
    assert.ok(get('adjust').disabled&&!get('stop').disabled&&d.open);
    assert.equal(get('feedback').scrollTop,0);
   }
   await get('stop').onclick();
   assert.equal(get('status').textContent,'Cancelled');assert.ok(get('stop').disabled);
   get('close').onclick();await done;
   assert.equal(starts,1);assert.equal(stops,3);assert.equal(changes,passive?0:1);
  }finally{globalThis.setTimeout=original;env.restore();}
 }
});
test('RFID Tune releases without stale live settings when an unsaved edit keeps the dialog open',async()=>{
 let release;
 const calls=[];
 const env=dom(async(_,op)=>{
  calls.push(op);
  if(op===0x23)return activityCatalog();
  if(op===0x20||op===0x24)return ticket();
  if(op===0x21)return tuneProgressFrame();
  assert.equal(op,0x22);return new Promise(resolve=>{release=resolve;});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='0';get('hex').value='01';get('hex').oninput();
  get('hz').value='123400';get('duty').value='456';get('tune').onclick();await turn();
  await get('adjust').onclick();assert.match(get('adjust-status').textContent,/Waiting/);
  get('close').onclick();await turn();
  assert.match(get('status').textContent,/Releasing/);
  assert.ok(get('adjust').disabled&&get('stop').disabled);
  assert.equal(get('detail').textContent,'');assert.equal(get('adjust-status').textContent,'');
  release(Uint8Array.of(0));await turn();
  assert.ok(!get('discard-panel').hidden);get('keep').onclick();
  assert.equal(get('status').textContent,'Released. Result unknown.');
  assert.ok(get('stop').disabled&&!get('tune').disabled);
  assert.equal(get('hex').value,'01');
  get('close').onclick();get('discard').onclick();await done;
  assert.deepEqual(calls,[0x23,0x20,0x21,0x24,0x22]);
 }finally{env.restore();}
});
test('RFID Tune Stop drains the current poll before release without restoring its live feedback',async()=>{
 for(const late of ['reading','invalid','done']){
  const original=globalThis.setTimeout;
  let refresh,resume,release,polls=0,stops=0;
  const env=dom(async(_,op)=>{
   if(op===0x23)return activityCatalog();
   if(op===0x20)return ticket();
   if(op===0x22){stops++;return new Promise(resolve=>{release=resolve;});}
   assert.equal(op,0x21);
   if(++polls===1)return tuneProgressFrame();
   if(polls===2)return new Promise(resolve=>{resume=resolve;});
   return tuneProgressFrame({stage:8,windows:2});
  });
  try{
   globalThis.setTimeout=cb=>{refresh=cb;};
   const done=showRfidNative(env.link),get=n=>env.body.children[0].querySelector('[data-'+n+']');
   await turn();get('hz').value='123400';get('duty').value='456';get('tune').onclick();
   await turn();assert.match(get('detail').textContent,/sample 1/);
   refresh();await turn();
   const stopped=get('stop').onclick();
   assert.ok(get('adjust').disabled&&get('stop').disabled);
   assert.equal(get('detail').textContent,'');
   resume(late==='invalid'?new Uint8Array(3):tuneProgressFrame({windows:2,stage:late==='done'?7:2}));
   await turn();
   if(late==='done'){
    await stopped;assert.equal(stops,0);assert.equal(polls,2);
    assert.equal(get('status').textContent,'Completed');assert.equal(get('detail').textContent,'Done');
   }else{
    assert.equal(stops,1);assert.equal(polls,2);
    assert.match(get('status').textContent,/Releasing/);assert.equal(get('detail').textContent,'');
    assert.ok(get('adjust').disabled&&get('stop').disabled);
    release(Uint8Array.of(0));await stopped;
    assert.equal(polls,3);assert.equal(get('status').textContent,'Cancelled');
   }
   assert.ok(!get('tune').disabled&&get('stop').disabled);
   get('close').onclick();await done;
  }finally{globalThis.setTimeout=original;env.restore();}
 }
});
test('RFID v2 Tune separates set values, quantized LEDC registers, CL feedback and report',()=>{
 const parse=bytes=>parseRfidStatus(bytes,7,catalog,{timerFeedback:true});
 const b=timerFrame({stage:7,measured:123390});
 for(let n=0;n<b.length;n++)assert.throws(()=>parse(b.slice(0,n)));
 assert.throws(()=>parseRfidStatus(b,7,catalog));
 assert.throws(()=>parseRfidStatus(b,7,catalog,{readActivity:true}));
 assert.throws(()=>parse(measurement()));
 assert.throws(()=>parse(timerFrame({op:13})));
 const result=parse(b);
 assert.deepEqual(result.field,{hz:123400,duty:456,windows:1,measured:123390,edges:3,present:true,
                               timerHz:123457,timerDuty:457});
 assert.equal(result.report,'Done');assert.equal(result.activity,null);
 for(const failed of [{timerHz:0},{timerHz:123525},{timerDuty:0},{timerDuty:459},{timerDuty:65535}]){
  assert.throws(()=>parse(timerFrame(failed)),/timer feedback/);
 }
 for(const timerDuty of [454,455,456,458]){
  // All are within two thousandths of the target, but none represents 117 LEDC ticks.
  assert.throws(()=>parse(timerFrame({timerDuty})),/timer feedback/);
  assert.throws(()=>parseRfidStatus(tuneProgressFrame({timerDuty}),7,catalog,
     {timerFeedback:true,tuneProgress:true}),/timer feedback/);
 }
 const early=timerFrame({windows:0});assert.equal(parse(early).field.timerDuty,0);
 for(const index of [44,45,46,47,48,49]){
  const stale=early.slice();stale[index]=1;assert.throws(()=>parse(stale),/timer feedback/);
 }
 for(const [hz,timerHz,duty,timerDuty] of [[62500,62500,100,102],[140000,140105,900,898]]){
  assert.equal(parse(timerFrame({hz,timerHz,duty,timerDuty})).field.timerHz,timerHz);
 }
});
test('RFID Tune v2 accepts the P4 divider and duty rounding across the full editor range',()=>{
 const b=timerFrame(),v=new DataView(b.buffer),parse=()=>parseRfidStatus(b,7,catalog,{timerFeedback:true});
 // P4 uses 80 MHz and an eight-bit fractional divider with a 256-tick period.
 let worst=0;
 for(let hz=62500;hz<=140000;hz++){
  const divider=Math.round(80000000/hz),actual=Math.round(80000000/divider);
  v.setUint32(24,hz,true);v.setUint32(44,actual,true);
  assert.equal(parse().field.timerHz,actual);
  worst=Math.max(worst,Math.abs(actual-hz));
 }
 assert.equal(worst,122);
 for(let duty=100;duty<=900;duty++){
  const ticks=Math.round(256*duty/1000),actual=Math.round(ticks*1000/256);
  v.setUint16(36,duty,true);v.setUint16(48,actual,true);
  assert.equal(parse().field.timerDuty,actual);
  for(const adjacent of [actual-1,actual+1]){
   v.setUint16(48,adjacent,true);
   assert.throws(parse,/timer feedback/);
  }
 }
 for(const timerHz of [124875,125125])assert.equal(parseRfidStatus(
  timerFrame({hz:125000,timerHz}),7,catalog,{timerFeedback:true}).field.timerHz,timerHz);
 for(const timerHz of [124874,125126,0xffffffff])assert.throws(()=>parseRfidStatus(
  timerFrame({hz:125000,timerHz}),7,catalog,{timerFeedback:true}),/timer feedback/);
});
test('RFID Tune v2 rejects stale windows, changing data at the same index and late downgrade',async()=>{
 let reply=timerFrame({windows:2}),reject=false;const polls=[];
 const s=session(async(_,op,p)=>{
  if(op===0x20)return ticket();
  if(op===0x22)return Uint8Array.of(0);
  assert.equal(op,0x21);polls.push(p.length);
  if(reject)throw Object.assign(Error('refused'),{deviceStatus:4});
  return reply;
 });
 s.catalog=parseRfidCatalog(activityCatalog());await s.start(timerRequest);
 const first=await s.status();first.field.timerHz=1;
 assert.equal((await s.status()).field.timerHz,123457);
 for(const bad of [timerFrame({windows:1}),timerFrame({windows:2,timerHz:123456}),timerFrame({windows:2,edges:5})]){
  reply=bad;await assert.rejects(s.status(),/sample history/);assert.ok(!s.canAdjust);
 }
 reject=true;await assert.rejects(s.status(),/refused/);assert.deepEqual(polls,[5,5,5,5,5,5]);
 reject=false;await s.stop();await s.start(timerRequest);
 reply=timerFrame({windows:1});assert.equal((await s.status()).field.windows,1);s.dispose();
});
test('RFID explicit Tune fallback is scoped to that operation and never submits another job',async()=>{
 const calls=[];let job;
 const s=session(async(_,op,p)=>{
  calls.push([op,p.length]);
  if(op===0x20){job=p[1];return ticket();}
  if(job===0)return activityFrame({stage:7});
  if(p.length===5)throw Object.assign(Error('legacy'),{deviceStatus:3});
  return measurement({stage:7});
 });
 s.catalog=parseRfidCatalog(activityCatalog());
 await s.start(tuneRequest);assert.equal((await s.status()).field.timerHz,undefined);
 await s.status();await s.start({operation:'read'});assert.equal((await s.status()).activity.signalStarts,2);
 assert.deepEqual(calls,[[32,18],[33,5],[33,4],[33,4],[32,12],[33,5]]);
 s.dispose();
});
test('RFID dialog labels the applied target, timer setting and measured feedback separately',async()=>{
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20)return ticket();
  if(op===0x22)return Uint8Array.of(0);
  assert.equal(op,0x21);assert.deepEqual([...p],[7,0,0,0,6]);
  return tuneProgressFrame({measured:123390});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('hz').value='123400';get('duty').value='456';get('tune').onclick();await turn();
  assert.match(get('detail').textContent,/Set 123400 Hz · 45\.6%\nLEDC timer 123457 Hz · 45\.7%\nField present · 123390 Hz/);
  get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID brief is a bounded final-only ASCII line following the exact record and optional read activity',()=>{
 for(const read of [true,false]){
  const base=read?activityFrame({stage:7}):frame({operation:4});
  const parse=b=>parseRfidStatus(b,7,catalog,{readActivity:read,withBrief:true});
  const result=briefFrame(base,'Variant  EM4100/64');
  const status=parse(result);
  assert.equal(status.brief,'Variant  EM4100/64');
  assert.deepEqual(status.record.data,new Uint8Array(5));assert.equal(!!status.activity,read);
  assert.equal(parse(briefFrame(base,'x'.repeat(39))).brief.length,39);
  for(let i=0;i<result.length;i++)assert.throws(()=>parse(result.subarray(0,i)));
  assert.throws(()=>parse(base));
  assert.throws(()=>parseRfidStatus(result,7,catalog,{withBrief:true,readActivity:!read}));
  assert.throws(()=>parseRfidStatus(result,7,catalog,{readActivity:read}));
  assert.throws(()=>parse(Uint8Array.of(...result,0)));
  for(const bad of ['',' ', 'x'.repeat(40),' a','b ','ó','a\nb','a\0','\x7f','A\tB','\u202e'])
   assert.throws(()=>parse(briefFrame(base,bad)));
  const active=read?activityFrame():frame({stage:1,operation:4,record:false,active:true});
  assert.equal(parse(briefFrame(active)).brief,'');
  assert.throws(()=>parse(briefFrame(active,'Not done')));
  const corrupt=briefFrame(base,'A');corrupt[corrupt.length-1]=0xff;
  assert.throws(()=>parse(corrupt));
  const early=briefFrame(base,'Premature');early[1]=6;early[3]|=1;
  assert.throws(()=>parse(early));
 }
});
test('RFID event suffix checks transitions, phase order, totals and cleanup',()=>{
 const parse=b=>parseRfidStatus(b,7,catalog,{readActivity:true,withBrief:true,readEvents:true});
 const complete=completedEvents();
 const status=parse(complete);
 assert.equal(status.brief,'Variant  EM4100/64');
 assert.deepEqual(status.history,{count:10,events:[4,2,1,3,5,6,4,7]});
 for(let n=0;n<complete.length;n++)assert.throws(()=>parse(complete.slice(0,n)));
 assert.throws(()=>parse(Uint8Array.of(...complete,0)));
 for(const options of [{readActivity:true,readEvents:true},{withBrief:true,readEvents:true},{withBrief:true,readActivity:true}])
  assert.throws(()=>parseRfidStatus(complete,7,catalog,options));
 for(let i=1;i<=12;i++)for(const code of [0,255]){
  const bad=complete.slice();bad[bad.length-i]=code;
  if(bad[bad.length-i]!==complete[complete.length-i])assert.throws(()=>parse(bad));
 }
 for(const events of [[4,1,2,3,5,6,4,7],[4,2,1,3,5,6,3,7],[4,2,1,3,6,5,4,7],
                       [4,2,1,3,5,7,4,7],[4,2,1,3,5,6,4,4]]){
  const bad=complete.slice();bad.set(events,bad.length-8);
  assert.throws(()=>parse(bad));
 }
 const single=(events,options)=>eventFrame(briefFrame(activityFrame({
   flags:1,signals:0,ask:1,psk:0,candidates:0,...options})),events);
 const initial=single([],{stage:1,ask:0,mode:0});initial.fill(0,16,20);
 assert.deepEqual(parse(initial).history,{count:0,events:[]});
 assert.deepEqual(parse(single([2,2,2],{flags:2,ask:0,psk:3,mode:2})).history.events,[2,2,2]);
 for(const stage of [6,8]){
  const f=single([1,3,5,6,4],{stage,signals:1,candidates:1});
  assert.deepEqual(parse(f).history.events,[1,3,5,6,4]);
 }
 assert.throws(()=>parse(single([3,4,1],{signals:1})));
 assert.throws(()=>parse(single([1,3,3,4,4],{signals:2})));
 assert.throws(()=>parse(single([1,5,6,5,6,2,1],{flags:17,candidates:2,ask:2,psk:1})));
 assert.throws(()=>parse(single([1,3,2],{flags:22,signals:1,psk:1,mode:2})));
 assert.throws(()=>parse(single([1,3],{flags:9,candidates:1})));
 assert.throws(()=>parse(eventFrame(briefFrame(frame({operation:4}),'OK'),[])));
});
test('RFID event history protects overlap and retained snapshots and resets on a new ticket',async()=>{
 const activity=(events,flags,signals,candidates)=>eventFrame(briefFrame(activityFrame({
  ask:1,psk:0,flags,signals,candidates})),events);
 let reply=activity([1,3,4],17,1,0);
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20)return ticket();
  if(op===0x22)return Uint8Array.of(0);
  assert.deepEqual([...p],[7,0,0,0,4]);return reply;
 }),{readEvents:true});
 s.catalog=parseRfidCatalog(activityCatalog());await s.start({operation:'read'});
 const first=await s.status();first.history.events[1]=5;
 assert.deepEqual((await s.status()).history.events,[1,3,4]);
 reply=activity([1,5,3,4],25,1,1);
 await assert.rejects(s.status(),/event history changed/);
 reply=activity([1,3,4,5],25,1,1);assert.equal((await s.status()).history.count,4);
 reply=activity([1,3,4,5,3,4,3,4,3],29,4,1);assert.equal((await s.status()).history.events.length,8);
 reply=activity([1,3,4,3,4,5,3,4,3,4],25,4,1);await assert.rejects(s.status(),/event history changed/);
 reply=activity([1,3,4,5,3,4,3,4,3,4,3,4,3,4,3,4,3,4],25,8,1);
 assert.equal((await s.status()).history.count,18);
 await s.stop();await s.start({operation:'read'});
 reply=activity([1],17,0,0);assert.deepEqual((await s.status()).history.events,[1]);
 s.dispose();assert.equal(s.lastActivity,null);
});
for(const format of [5,7]){
 const summaryOption=format===7?{isoSummary:true}:{animalSummary:true};
 const summaryFrame=base=>displayFrame(base,format);
 test('RFID v'+format+' retains event and record bounds with a display summary on Read and Load',()=>{
  for(const read of [true,false]){
   const options={withBrief:true,...summaryOption,readActivity:read,readEvents:read};
   const parse=reply=>parseRfidStatus(reply,7,catalog,options);
   const result=read?summaryFrame(completedEvents()):summaryFrame(briefFrame(frame({operation:4}),'x'.repeat(39)));
   const accepted=parse(result);
   assert.equal(accepted.brief,read?'Variant  EM4100/64':'x'.repeat(39));
   assert.equal(!!accepted.history,read);assert.equal(!!accepted.activity,read);
   for(let i=0;i<result.length;i++)assert.throws(()=>parse(result.slice(0,i)));
   for(const bad of [0,1,2,3,4,5,6,7,8].filter(n=>n!==format))
    assert.throws(()=>parse(Uint8Array.of(bad,...result.slice(1))));
   assert.throws(()=>parseRfidStatus(result,7,catalog,{...options,animalSummary:true,isoSummary:true}));
   for(const bad of [{withBrief:false},{readEvents:!read},{readActivity:!read},{timerFeedback:true}])
    assert.throws(()=>parseRfidStatus(result,7,catalog,{...options,...bad}));
   assert.throws(()=>parse(Uint8Array.of(...result,0)));
   for(const value of ['','\n',' x','x ','x'.repeat(40),'x\0x','\u202e']){
    const base=briefFrame(read?activityFrame({stage:7}):frame({operation:4}),value);
    assert.throws(()=>parse(summaryFrame(read?eventFrame(base,[1,3,4,2,1,3,5,6,4,7]):base)));
   }
  }
 });
 test('RFID v'+format+' negotiates each operation once and never repeats Start on fallback',async()=>{
  const readVersions=[7,5,4,3,2,1].filter(v=>v<=format);
  const loadVersions=[7,5,3,1].filter(v=>v<=format);
  for(const supported of readVersions){
   let operation;
   const polls=[],starts=[];
   const s=new RfidSession(linkWith(async(_,op,p)=>{
    if(op===0x20){operation=p[1];starts.push(operation);return ticket();}
    assert.equal(op,0x21);assert.deepEqual(p.slice(0,4),ticket());
    const version=p[4]??1;
    polls.push([operation,version]);
    if(version>supported)throw Object.assign(Error('older firmware'),{deviceStatus:version%2?3:4});
    if(operation===0){
     return [null,frame(),activityFrame({stage:7}),briefFrame(activityFrame({stage:7}),'OK'),
      completedEvents(),displayFrame(completedEvents(),5),null,displayFrame(completedEvents(),7)][version];
    }
    assert.equal(operation,4);
    if(version===1)return frame({operation});
    assert.ok([3,5,7].includes(version));
    const legacy=briefFrame(frame({operation}),'OK');
    return version===3?legacy:displayFrame(legacy,version);
   }),summaryOption);
   s.catalog=parseRfidCatalog(activityCatalog());
   for(let run=0;run<2;run++){
    await s.start({operation:'read'});
    assert.equal(!!(await s.status()).history,supported>=4);
    await s.start({operation:'load',name:'Test.rfid'});
    const load=await s.status();assert.equal(load.history,null);assert.equal(!!load.brief,supported>=3);
   }
   const loadVersion=loadVersions.find(v=>v<=supported);
   assert.deepEqual(starts,[0,4,0,4]);
   assert.deepEqual(polls,[...readVersions.filter(v=>v>=supported).map(v=>[0,v]),
    ...loadVersions.filter(v=>v>=loadVersion).map(v=>[4,v]),[0,supported],[4,loadVersion]]);
   s.dispose();
  }
 });
 test('RFID v'+format+' rejects silent downgrade, uncertain response and late refusal',async()=>{
  for(const failure of ['old','timeout','late']){
   let starts=0,polls=0;
   const s=new RfidSession(linkWith(async(_,op,p)=>{
    if(op===0x20){starts++;return ticket();}
    assert.equal(op,0x21);assert.equal(p[4],format);polls++;
    const old=briefFrame(frame({operation:4}),'OK');
    if(failure==='old')return format===7?displayFrame(old,5):old;
    if(failure==='timeout')throw Error('timeout');
    if(polls===1)return summaryFrame(old);
    throw Object.assign(Error('no longer supported'),{deviceStatus:4});
   }),summaryOption);
   s.catalog=parseRfidCatalog(activityCatalog());
   await s.start({operation:'load',name:'Pet.rfid'});
   if(failure==='late')assert.equal((await s.status()).brief,'OK');
   await assert.rejects(s.status());assert.equal(starts,1);assert.equal(polls,failure==='late'?2:1);
   s.dispose();
  }
 });
}
test('RFID v7 keeps the first accepted active Read version through completion and late refusal',async()=>{
 for(const version of [7,5]){
  const calls=[];let accepted=0;
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20){calls.push('Start');return ticket();}
   assert.equal(op,0x21);assert.deepEqual(p.slice(0,4),ticket());calls.push(p[4]);
   if(p[4]!==version||accepted===1){
    if(p[4]===version)accepted++;
    throw Object.assign(Error('refused'),{deviceStatus:4});
   }
   const ongoing=eventFrame(briefFrame(activityFrame()),[1,3,4,2,1,3,5,6,4]);
   return displayFrame(accepted++===0?ongoing:completedEvents(),version);
  }),{isoSummary:true});
  s.catalog=parseRfidCatalog(activityCatalog());
  await s.start({operation:'read'});
  const reading=await s.status();
  assert.equal(reading.brief,'');assert.equal(reading.history.count,9);assert.ok(s.attempted);
  await assert.rejects(s.status(),/refused/);assert.ok(s.attempted);
  const done=await s.status();
  assert.equal(done.history.count,10);assert.equal(done.brief,'Variant  EM4100/64');assert.ok(!s.attempted);
  assert.deepEqual(calls,['Start',...(version===5?[7]:[]),version,version,version]);
  s.dispose();
 }
});
test('RFID v7 uses the basic ticket on an unlabeled catalog',async()=>{
 const calls=[];let operation;
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20){operation=p[1];return ticket();}
  assert.equal(op,0x21);assert.deepEqual(p,ticket());
  calls.push(operation);
  return frame({operation});
 }),{isoSummary:true,tuneProgress:true});
 s.catalog=catalog;
 for(const req of [{operation:'read'},{operation:'load',name:'Pet.rfid'}]){
  await s.start(req);const done=await s.status();
  assert.equal(done.brief,'');assert.equal(done.history,null);
 }
 assert.deepEqual(calls,[0,4]);s.dispose();
});
for(const animal of [0,1])for(const extra of [true,false])
test('RFID browser keeps the FDX-B summary until editing, animal '+animal+', extra '+extra,async()=>{
 const code='076-000000000001 BR/BRA 23.44C/74.20F'+(extra?'':'?');
 const values=Uint8Array.of(128,0,0,0,0,200,extra?128:0,animal,128,0,0);
 const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return Uint8Array.from([2,26,...catalog.flatMap(e=>{
   const name=e.id===11?'FDX-B':e.name;
   return [e.id,e.id===11?values.length:e.size,1,name.length,...new TextEncoder().encode(name),0];
  })]);
  if(op===0x20){assert.equal(p[1],0);return ticket();}
  assert.equal(op,0x21);assert.deepEqual([...p],[7,0,0,0,7]);
  const old=activityFrame({stage:7});
  const data=Uint8Array.of(...old.slice(0,24),...values,...old.slice(29));
  data[20]=11;data[21]=values.length;
  return displayFrame(eventFrame(briefFrame(data,code),[1,3,4,2,1,3,5,6,4,7]));
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='255';get('read').onclick();await turn();
  assert.equal(get('size').textContent,'FDX-B · 11 data bytes\n'+code);
  assert.equal(get('hex').value,'8000000000C8'+(extra?'80':'00')+'0'+animal+'800000');
  get('hex').value='';get('hex').oninput();assert.ok(!get('size').textContent.includes(code));
  assert.deepEqual(calls,[0x23,0x20,0x21]);get('close').onclick();get('discard').onclick();await done;
 }finally{env.restore();}
});
test('RFID v4 retries only an explicitly rejected initial query on the same ticket',async()=>{
 for(const accepted of [1,2,3,4]){
  const calls=[];let starts=0;
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20){starts++;return ticket();}
   assert.equal(op,0x21);assert.deepEqual(p.slice(0,4),ticket());
   const version=p[4]??1;calls.push(version);
   if(version>accepted)throw Object.assign(Error('older firmware'),{deviceStatus:version%2?3:4});
   return [null,frame(),activityFrame({stage:7}),briefFrame(activityFrame({stage:7}),'OK'),completedEvents()][version];
  }),{readEvents:true});
  s.catalog=parseRfidCatalog(activityCatalog());await s.start({operation:'read'});
  assert.equal(!!(await s.status()).history,accepted===4);await s.status();
  assert.deepEqual(calls,[...[4,3,2,1].filter(i=>i>=accepted),accepted]);
  assert.equal(starts,1);s.dispose();
 }
 for(const bad of ['timeout','malformed','late']){
  const calls=[];
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20)return ticket();
   calls.push(p[4]);assert.equal(op,0x21);
   if(bad==='late'&&calls.length===1)return eventFrame(briefFrame(activityFrame()),[1,3,4,2,5,6,1,3,4]);
   if(bad==='malformed')return briefFrame(activityFrame());
   throw Object.assign(Error(bad),bad==='late'?{deviceStatus:4}:{});
  }),{readEvents:true});
  s.catalog=parseRfidCatalog(activityCatalog());await s.start({operation:'read'});
  if(bad==='late')assert.equal((await s.status()).history.count,9);
  await assert.rejects(s.status());assert.ok(s.attempted);
  assert.deepEqual(calls,bad==='late'?[4,4]:[4]);s.dispose();
 }
});
test('RFID brief negotiation caches Read and Load separately and keeps old tickets byte-compatible',async()=>{
 for(const code of [3,4]){
  let job;const calls=[],starts=[];
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20){job=p[1];starts.push(job);return ticket();}
   assert.equal(op,0x21);calls.push([job,p[4]??1]);
   if(p[4]===3)throw Object.assign(Error('old device'),{deviceStatus:code});
   if(job===4){assert.equal(p.length,4);return frame({operation:4});}
   assert.equal(p[4],2);return activityFrame({stage:7});
  }),{brief:true});
  s.catalog=parseRfidCatalog(activityCatalog());
  for(let i=0;i<2;i++){
   await s.start({operation:'read'});const read=await s.status();
   assert.equal(read.brief,'');assert.equal(read.activity.signalStarts,2);
   await s.start({operation:'load',name:'A.rfid'});const loaded=await s.status();
   assert.equal(loaded.brief,'');assert.equal(loaded.activity,null);
  }
  assert.deepEqual(starts,[0,4,0,4]);
  assert.deepEqual(calls,[[0,3],[0,2],[4,3],[4,1],[0,2],[4,1]]);s.dispose();
 }
});
test('RFID brief downgrades to the original Read POLL only on explicit initial rejection of both variants',async()=>{
 const calls=[];let starts=0;
 const s=new RfidSession(linkWith(async(_,op,p)=>{
  if(op===0x20){starts++;return ticket();}
  assert.equal(op,0x21);calls.push(p[4]??1);
  if(p.length===5)throw Object.assign(Error('unsupported'),{deviceStatus:3});
  return frame();
 }),{brief:true});
 s.catalog=parseRfidCatalog(activityCatalog());await s.start({operation:'read'});
 assert.equal((await s.status()).brief,'');await s.status();
 assert.deepEqual(calls,[3,2,1,1]);assert.equal(starts,1);s.dispose();
});
test('RFID rejects silent brief downgrade, transport failures and a later refusal of a proven version',async()=>{
 for(const opName of ['load','read']){
  let polls=0,starts=0,reject;
  const s=new RfidSession(linkWith(async(_,op,p)=>{
   if(op===0x20){starts++;return ticket();}
   assert.equal(op,0x21);assert.deepEqual([...p],[7,0,0,0,3]);polls++;
   if(reject==='v1')return frame({operation:opName==='read'?0:4});
   if(reject)throw Object.assign(Error('refused'),{deviceStatus:reject===-1?undefined:reject});
   return briefFrame(opName==='read'?activityFrame({stage:7}):frame({operation:4}),'OK');
  }),{brief:true});
  s.catalog=parseRfidCatalog(activityCatalog());
  await s.start(opName==='load'?{operation:'load',name:'X.rfid'}:{operation:'read'});
  for(const error of ['v1',1,-1]){
   reject=error;await assert.rejects(s.status());assert.ok(s.attempted);
  }
  reject=0;assert.equal((await s.status()).brief,'OK');
  reject=3;await assert.rejects(s.status(),/refused/);assert.equal(polls,5);assert.equal(starts,1);s.dispose();
 }
});
test('RFID opt-in read activity is bounded, validates the mode and never overlaps the record',()=>{
 const parse=b=>parseRfidStatus(b,7,catalog,{readActivity:true});
 const live=activityFrame();
 assert.deepEqual(parse(live).activity,{signalStarts:2,askStarts:2,pskStarts:1,candidateStarts:1,lastMode:1});
 assert.equal(parse(live).readFlags,17);
 assert.throws(()=>parseRfidStatus(live,7,catalog));
 assert.throws(()=>parse(frame()));
 const done=activityFrame({stage:7});done.set([1,2,3,4,5],24);
 assert.deepEqual([...parse(done).record.data],[1,2,3,4,5]);
 assert.equal(parse(done).activity.signalStarts,2);
 assert.equal(parse(activityFrame({stage:8})).readFlags,0);
 for(let length=24;length<done.length;length++)assert.throws(()=>parse(done.subarray(0,length)));
 for(const bad of [{mode:0},{mode:3},{ask:0},{ask:60},{flags:18},{candidates:4},{signals:9},
  {flags:21,signals:0},{flags:25,candidates:0},{stage:1},{stage:7,candidates:0}]){
  assert.throws(()=>parse(activityFrame(bad)),/activity/);
 }
 for(const index of [2,4]){
  const bad=live.slice();bad[index]=1;assert.throws(()=>parse(bad));
 }
 const earlier=activityFrame({stage:1,signals:0,candidates:0,ask:0,psk:0,mode:0});earlier[17]=0;
 assert.equal(parse(earlier).activity.lastMode,0);
});
test('RFID v2 activity rejects reserved bytes, records before cleanup and impossible phase histories',()=>{
 const parse=b=>parseRfidStatus(b,7,catalog,{readActivity:true});
 for(const bad of [{ask:3},{psk:3},{ask:1,psk:1,mode:1},{ask:1,psk:0,mode:2,flags:2},
   {ask:2,psk:0},{flags:1},{ask:0,psk:1,mode:2,flags:18}])assert.throws(()=>parse(activityFrame(bad)),/activity/);
 const awaiting=activityFrame({stage:6});awaiting[20]=1;assert.throws(()=>parse(awaiting),/activity/);
 for(const stage of [6,9]){
  const b=activityFrame({stage:7});b[1]=stage;
  if(stage===6)b[3]|=1;else b[8]=1;
  assert.throws(()=>parse(b),/Inconsistent RFID operation result/);
 }
 const noPulses=activityFrame({signals:0});noPulses[17]=0;assert.throws(()=>parse(noPulses),/activity/);
 const waiting=parse(activityFrame({ask:1,psk:1,mode:2,flags:0}));
 assert.equal(waiting.activity.lastMode,2);assert.equal(waiting.readFlags,0);
 assert.equal(parse(activityFrame({ask:0,psk:2,mode:2,flags:2})).activity.pskStarts,2);
});
test('RFID v2 polling checks the accepted selector, phase budget and pulse monotonicity',async()=>{
 let b=activityFrame();
 const s=session(async(_,op)=>op===0x20?ticket():op===0x22?Uint8Array.of(0):b);
 s.catalog=parseRfidCatalog(activityCatalog());
 for(const [protocol,timeout,reply] of [
  [255,2000,activityFrame()],[253,6000,activityFrame()],[254,6000,activityFrame()],
  [255,6000,activityFrame({ask:0,psk:1,mode:2,flags:0})],
  [0,6000,activityFrame({stage:7})],[1,6000,activityFrame({ask:1,psk:0,stage:7})],
  [255,6000,activityFrame({ask:1,psk:0,flags:1})]]){
  b=reply;await s.start({operation:'read',protocol,timeout});
  await assert.rejects(s.status(),/requested mode/);assert.ok(s.attempted);await s.stop();
 }
 b=activityFrame({ask:0,psk:2,mode:2,flags:2});await s.start({operation:'read',protocol:254});
 assert.equal((await s.status()).activity.lastMode,2);
 b[17]--;await assert.rejects(s.status(),/backwards/);await s.stop();
 b=activityFrame({ask:1,psk:0,stage:7});await s.start({operation:'read',protocol:0});
 assert.equal((await s.status()).record.protocol,0);s.dispose();
});
test('RFID v1 fallback keeps the accepted reader filter and never retries the action on a mismatch',async()=>{
 for(const [reader,flags,protocol,accepted] of [
  [0,1,1,false],[0,1,0,true],[253,2,0,false],[253,3,0,true],
  [254,1,0,false],[254,2,0,true],[255,2,0,true]
 ]){
  let starts=0;
  const b=frame();b[20]=protocol;
  const s=session(async(_,op,p)=>{
   if(op===0x20){starts++;return ticket();}
   if(op===0x22)return Uint8Array.of(0);
   if(p.length!==4)throw Object.assign(Error('legacy'),{deviceStatus:3});
   return b;
  });
  const c=activityCatalog();c[4]=flags;s.catalog=parseRfidCatalog(c);
  await s.start({operation:'read',protocol:reader});
  if(accepted)assert.equal((await s.status()).record.protocol,protocol);
  else{await assert.rejects(s.status(),/requested mode/);assert.ok(s.attempted);await s.stop();}
  assert.equal(starts,1);s.dispose();
 }
});
test('RFID progress falls back on explicit legacy rejection only and never resends START',async()=>{
 for(const code of [3,4,1,undefined]){
  let starts=0;const polls=[];
  const s=session(async(_,op,p)=>{
   if(op===0x20){starts++;return ticket();}
   assert.equal(op,0x21);polls.push([...p]);
   if(p.length===5)throw Object.assign(Error('no activity'),{deviceStatus:code});
   return frame();
  });
  s.catalog=parseRfidCatalog(activityCatalog());await s.start({operation:'read'});
  if(code===3||code===4){
   assert.equal((await s.status()).activity,null);
   assert.deepEqual(polls,[[7,0,0,0,2],[7,0,0,0]]);
   await s.status();assert.deepEqual(polls[2],[7,0,0,0]);
  }else{
   await assert.rejects(s.status(),/no activity/);assert.equal(polls.length,1);assert.ok(s.attempted);
  }
  assert.equal(starts,1);s.dispose();
 }
});
test('RFID progress never decreases during a ticket, resets on reentry and survives short signals',async()=>{
 let reply=activityFrame(),starts=0;
 const s=session(async(_,op,p)=>{
  if(op===0x20){starts++;return ticket();}
  if(op===0x22){assert.deepEqual(p,ticket());return Uint8Array.of(0);}
  assert.deepEqual([...p],[7,0,0,0,2]);return reply;
 });
 s.catalog=parseRfidCatalog(activityCatalog());await s.start({operation:'read'});
 const first=await s.status();first.activity.signalStarts=0;
 reply=activityFrame({signals:1});await assert.rejects(s.status(),/backwards/);
 reply=activityFrame().subarray(0,31);await assert.rejects(s.status(),/activity/);
 assert.ok(s.attempted);await s.stop();
 await s.start({operation:'read'});reply=activityFrame({stage:7,signals:0});
 assert.equal((await s.status()).activity.signalStarts,0);assert.equal(starts,2);s.dispose();
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20)return ticket();
  assert.deepEqual([...p],[7,0,0,0,7]);return displayFrame(completedEvents());
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='255';get('read').onclick();await turn();
  assert.match(get('status').textContent,/Last mode ASK .*Phases ASK 2 .*PSK 1 .*Signals 2 .*Candidates 1/);
  assert.equal(get('detail').textContent,
   'Read events 3–10\n3. Signal ended\n4. PSK started\n5. ASK started\n6. Signal detected\n'+
   '7. Confirming\n8. Confirmation ended\n9. Signal ended\n10. Read complete');
  get('close').onclick();get('discard').onclick();await done;
 }finally{env.restore();}
});
test('RFID browser preserves read counts across details and editing, then binds file prompts to the confirmed path',async()=>{
 const starts=[];let operation;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20){operation=p[1];starts.push(operation);return ticket();}
  assert.equal(op,0x21);
  if(operation===0){
   assert.deepEqual([...p],[7,0,0,0,7]);
   return displayFrame(completedEvents());
  }
  if(operation===9)return reportFrame(9,'Record details');
  if(operation===8){
   assert.deepEqual([...p],[7,0,0,0,9]);
   return fileFrame(frame({operation,record:false}));
  }
  return frame({operation,record:false});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  const name=value=>{get('name').value=value;get('name').oninput();};
  await turn();assert.ok(get('reading').hidden&&get('file-target').hidden);
  get('protocol').value='255';get('read').onclick();await turn();
  assert.equal(get('reading').textContent,'Unsaved reading');
  assert.equal(get('size').textContent,'P00 · 5 data bytes\nVariant  EM4100/64');
  get('info').onclick();await turn();
  assert.equal(get('detail').textContent,'Record details');
  assert.match(get('reading').textContent,/Unsaved reading .*Last mode ASK .*Phases ASK 2 .*PSK 1 .*Signals 2 .*Candidates 1/);
  get('hex').value='1234567890';get('hex').oninput();
  assert.match(get('reading').textContent,/Edited record .*Signals 2/);
  assert.equal(get('size').textContent,'P00 · 5 data bytes');
  assert.doesNotMatch(get('reading').textContent,/1234567890/);
  name('Café.rfid');assert.equal(get('file-target').textContent,'Edit or delete · /sdcard/rfid/Café.rfid');
  get('save').onclick();await turn();assert.ok(get('reading').hidden&&!get('reading').textContent);
  assert.match(get('file-target').textContent,/Café.rfid .*Last confirmed protocol P00/);
  get('edit-confirm').checked=get('delete-confirm').checked=true;
  get('delete-confirm').onchange();
  assert.equal(get('delete-preview').textContent,'Last reviewed data · 12 34 56 78 90');
  name('Other.rfid');
  assert.ok(get('delete-preview').hidden&&!get('delete-preview').textContent);
  assert.ok(!get('delete-confirm').checked&&!get('edit-confirm').checked);
  assert.equal(get('file-target').textContent,'Edit or delete · /sdcard/rfid/Other.rfid');
  name('Café.rfid');get('destination').value='B.rfid';get('rename').onclick();await turn();
  assert.match(get('file-target').textContent,/B.rfid .*Last confirmed protocol P00/);
  get('delete-confirm').checked=true;get('delete-confirm').onchange();
  assert.match(get('delete-preview').textContent,/12 34 56 78 90/);
  get('protocol').value='1';get('protocol').onchange();
  get('delete-confirm').checked=true;get('delete-confirm').onchange();
  assert.ok(get('delete-preview').hidden&&!get('delete-preview').textContent);
  assert.match(get('file-target').textContent,/B.rfid .*Last confirmed protocol P00/);
  get('hex').value='0000000000';get('hex').oninput();get('edit-confirm').checked=true;
  get('edit').onclick();await turn();assert.match(get('file-target').textContent,/B.rfid .*Last confirmed protocol P01/);
  get('delete-confirm').checked=true;get('delete').onclick();await turn();
  assert.ok(get('file-target').hidden&&!get('file-target').textContent);
  name('B.rfid');assert.doesNotMatch(get('file-target').textContent,/P01/);
  get('close').onclick();await done;assert.deepEqual(starts,[0,9,3,7,8,6]);
 }finally{env.restore();}
});
test('RFID manual draft keeps its selected protocol and bytes until explicit discard or confirmed save',async()=>{
 const starts=[];let failure=0x10d;
 const env=dom(async(_,op,payload)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){starts.push(payload[1]);return ticket();}
  assert.equal(op,0x21);
  const status=frame({operation:3,stage:failure?9:7,record:false});
  new DataView(status.buffer).setInt32(8,failure,true);return status;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  const protocol=value=>{get('protocol').value=value;get('protocol').onchange();};
  const type=text=>{get('hex').value=text;get('hex').oninput();};
  protocol('0');type('123');protocol('0');assert.equal(get('hex').value,'123');
  get('edit-confirm').checked=true;protocol('1');
  assert.equal(get('protocol').value,'0');assert.ok(!get('edit-confirm').checked);
  assert.match(get('discard-message').textContent,/entered data.*change protocol/);
  get('keep').onclick();assert.equal(get('hex').value,'123');
  get('name').value='One.rfid';
  for(const action of ['read','load','close']){
   get(action).onclick();assert.ok(!get('discard-panel').hidden&&d.open&&get('retry').hidden);
   d.listeners.cancel({preventDefault(){}});
   assert.equal(get('hex').value,'123');assert.equal(get('protocol').value,'0');
  }
  assert.deepEqual(starts,[]);protocol('1');get('discard').onclick();
  assert.equal(get('protocol').value,'1');assert.equal(get('hex').value,'');
  assert.match(get('status').textContent,/Draft discarded/);
  type('0000000000');get('save').onclick();await turn();assert.equal(starts.length,1);
  protocol('2');get('keep').onclick();assert.equal(get('protocol').value,'1');
  assert.equal(get('hex').value,'0000000000');
  failure=0;get('name').value='Free.rfid';get('save').onclick();await turn();
  protocol('2');assert.ok(get('discard-panel').hidden);assert.equal(get('hex').value,'');
  type('AA');type('');get('close').onclick();await done;
  assert.deepEqual(starts,[3,3]);
 }finally{env.restore();}
});
test('RFID browser keeps the reading on Escape, declined load and refused retry, then saves once',async()=>{
 const starts=[];let operation,refuse=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   operation=p[1];starts.push([operation,p[2]]);
   if(refuse)throw Object.assign(Error('busy'),{deviceStatus:1});
   return ticket();
  }
  assert.equal(op,0x21);
  return frame({operation,record:operation===0});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();assert.ok(get('retry').hidden&&get('discard-panel').hidden);
  get('protocol').value='253';get('read').onclick();await turn();
  assert.equal(get('protocol').value,'0');assert.equal(get('hex').value,'0000000000');
  assert.ok(!get('retry').hidden);
  get('confirm').checked=true;get('retry').onclick();
  assert.ok(!get('discard-panel').hidden&&!get('confirm').checked);
  assert.match(get('discard-message').textContent,/read again/);
  for(const control of ['read','retry','load','close','protocol','delete','save','hex'])assert.ok(get(control).disabled);
  get('read').onclick();get('suggest').onclick();get('stop').onclick();
  let prevented=false;d.listeners.cancel({preventDefault(){prevented=true;}});
  assert.ok(prevented&&d.open&&get('discard-panel').hidden);
  get('name').value='B.rfid';get('load').onclick();assert.match(get('discard').textContent,/load the file/);
  get('keep').onclick();get('discard').onclick();
  get('protocol').value='1';get('protocol').onchange();assert.equal(get('protocol').value,'0');
  get('keep').onclick();assert.equal(get('hex').value,'0000000000');
  assert.deepEqual(starts,[[0,253]]);
  refuse=true;get('retry').onclick();get('discard').onclick();get('discard').onclick();await turn();
  assert.deepEqual(starts,[[0,253],[0,253]]);
  assert.match(get('status').textContent,/busy/);assert.equal(get('name').value,'B.rfid');
  assert.ok(!get('retry').hidden&&!get('retry').disabled);assert.equal(get('hex').value,'0000000000');
  refuse=false;get('save').onclick();await turn();
  assert.ok(get('retry').hidden);assert.deepEqual(starts.at(-1),[3,0]);
  get('close').onclick();await done;assert.equal(starts.length,3);
 }finally{env.restore();}
});
test('RFID browser only replaces an unsaved reading after confirmation and a verified load',async()=>{
 let operation,reader,fail=true;const calls=[];
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20){operation=p[1];reader=p[2];return ticket();}
  assert.equal(op,0x21);
  if(operation===0){const b=frame();b[20]=reader===255?0:reader;return b;}
  if(fail){const b=frame({operation,stage:9,record:false});b[8]=1;return b;}
  const b=frame({operation});b[20]=1;return b;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='255';get('read').onclick();await turn();
  get('name').value='New.rfid';get('load').onclick();get('discard').onclick();await turn();
  assert.equal(get('protocol').value,'0');assert.ok(!get('retry').hidden);
  fail=false;get('load').onclick();get('discard').onclick();await turn();
  assert.equal(get('protocol').value,'1');assert.ok(get('retry').hidden);
  get('read').onclick();await turn();
  assert.equal(reader,1);assert.ok(!get('retry').hidden);
  get('protocol').value='254';get('protocol').onchange();assert.equal(get('protocol').value,'1');
  get('discard').onclick();assert.equal(get('protocol').value,'254');
  assert.equal(get('hex').value,'');assert.ok(get('retry').hidden);
  assert.match(get('status').textContent,/discarded/);
  get('close').onclick();await done;
  assert.deepEqual(calls,[0x23,0x20,0x21,0x20,0x21,0x20,0x21,0x20,0x21]);
 }finally{env.restore();}
});
test('RFID close releases an active job before the discard prompt and disconnect invalidates all choices',async()=>{
 const calls=[];let reads=0;
 const env=dom(async(_,op,p)=>{
  calls.push(op);
  if(op===0x23)return catalogBytes();
  if(op===0x20){assert.equal(p[2],255);reads++;return ticket();}
  if(op===0x22){assert.deepEqual(p,ticket());return Uint8Array.of(0);}
  assert.equal(op,0x21);
  return reads===1?frame():frame({stage:2,active:true,record:false});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('protocol').value='255';get('read').onclick();await turn();
  get('retry').onclick();get('discard').onclick();await turn();
  assert.ok(!get('stop').disabled&&!get('actions').hidden&&!get('feedback').hidden);
  get('close').onclick();await turn();assert.deepEqual(calls,[0x23,0x20,0x21,0x20,0x21,0x22]);
  assert.ok(d.open&&!get('discard-panel').hidden);get('keep').onclick();
  assert.equal(get('hex').value,'0000000000');
  get('retry').onclick();assert.ok(!get('discard-panel').hidden);
  env.link.dispatchEvent(new Event('disconnected'));get('discard').onclick();await done;
  get('discard').onclick();await turn();assert.equal(reads,2);assert.ok(d.removed);
  assert.equal(get('hex').value,'');assert.equal(get('reading').textContent,'');
 }finally{env.restore();}
});
test('RFID folder envelopes validate UTF-8 paths, cursors, file masks and legacy isolation',()=>{
 const scoped={operation:'list',folder:'Box/Café',name:'A'};
 const mixed=encodeRfidRequest({operation:'load',folder:'A',name:'Upper.RfId'},catalog);
 assert.equal(new TextDecoder().decode(mixed.slice(12)),'Upper.RfIdA');
 assert.throws(()=>encodeRfidRequest({operation:'signal',protocol:253,name:'Text.TXT'},catalog));
 const request=encodeRfidRequest(scoped,catalog);
 assert.equal(request[0],2);assert.deepEqual([...request.slice(8,12)],[0,1,9,0]);
 assert.equal(new TextDecoder().decode(request.slice(12)),'ABox/Café');
 assert.equal(encodeRfidRequest({operation:'list'},catalog)[0],1);
 assert.equal(encodeRfidRequest({operation:'list',folder:''},catalog)[0],2);
 const source='a'.repeat(58)+'.rfid',destination='b'.repeat(58)+'.rfid',folder='X'.repeat(63);
 assert.equal(encodeRfidRequest({operation:'rename',name:source,destination,folder},catalog).length,201);
 for(const bad of [null,42,'../outside','a//x','/root','Box\\A','a/','a/.hidden','a/..','a/ ','a.','X'.repeat(64),'é'.repeat(32),'\u0000','\ud800']){
  assert.throws(()=>encodeRfidRequest({...scoped,folder:bad},catalog));
 }
 for(const req of [{operation:'load',name:source,folder:''},{operation:'read',folder:'A'},
  {operation:'signal',protocol:253,folder:'A'},{operation:'list',name:'A/B',folder:''},
  {operation:'list',name:'..',folder:''},{operation:'list',target:1,folder:'A'}]){
  assert.throws(()=>encodeRfidRequest(req,catalog));
 }
 const rows=frame({operation:5,record:false,files:['AAA','B.rfid','C.rfid']});
 rows[20]=5;
 assert.throws(()=>parseRfidStatus(rows,7,catalog));
 assert.throws(()=>parseRfidStatus(rows,7,catalog,{folder}));
 const state=parseRfidStatus(rows,7,catalog,{folder:''});
 assert.equal(state.folderMask,5);assert.deepEqual(state.files,['AAA','B.rfid','C.rfid']);
 rows[20]=9;assert.throws(()=>parseRfidStatus(rows,7,catalog,{folder:''}));
 const mixedPage=frame({operation:5,record:false,files:['C.RfId']});
 assert.throws(()=>parseRfidStatus(mixedPage,7,catalog));
 assert.deepEqual(parseRfidStatus(mixedPage,7,catalog,{folder:''}).files,['C.RfId']);
 const allowed=frame({operation:5,record:false,files:['Assets','assets.rfid']});
 allowed[20]=1;
 assert.deepEqual(parseRfidStatus(allowed,7,catalog,{folder:'Box'}).files,['Assets','assets.rfid']);
 for(const entry of ['A/B','..','/','foo ','a.','assets']){
  const invalid=frame({operation:5,record:false,files:[entry]});invalid[20]=1;
  assert.throws(()=>parseRfidStatus(invalid,7,catalog,{folder:''}));
 }
});
for(const operation of [4,8]){
 const load=operation===4;
 const name=load?'load':'edit';
 const success=()=>load?briefFrame(frame({operation}),'Verified'):frame({operation,record:false});
 test('RFID v9 bounds and error consistency for '+name,()=>{
  const options={fileDiagnostics:true,withBrief:load};
  const parse=b=>parseRfidStatus(b,7,catalog,options);
  const done=fileFrame(success());
  const ok=parse(done);
  assert.equal(ok.brief,load?'Verified':'');assert.equal(ok.fileProblem,undefined);
  for(let n=0;n<done.length;n++)assert.throws(()=>parse(done.slice(0,n)));
  assert.throws(()=>parse(Uint8Array.of(...done,0)));
  for(const change of [{withBrief:!load},{isoSummary:true},{animalSummary:true},{readActivity:true},
   {fileDiagnostics:false},{timerFeedback:true},{withRawProgress:true},{tuneProgress:true},{readEvents:true}])
   assert.throws(()=>parseRfidStatus(done,7,catalog,{...options,...change}));
  for(const stage of [1,6,8]){
   const base=frame({operation,stage,active:stage!==8,record:false});
   const body=load?briefFrame(base):base;
   assert.equal(parse(fileFrame(body)).fileProblem,undefined);
   assert.throws(()=>parse(fileFrame(body,1,3)));
  }
  assert.equal(parse(failedFile(operation,0,0,0x105)).fileProblem,undefined);
  for(let code=1;code<=7;code++){
   const bad=failedFile(operation,code,512),issue=parse(bad).fileProblem;
   assert.equal(issue.line,512);assert.equal(issue.code,code);assert.ok(issue.reason);
   assert.throws(()=>parse(fileFrame(success(),code,1)));
   assert.throws(()=>parse(failedFile(operation,code,513)));
   assert.throws(()=>parse(failedFile(operation,code,1,code<4?0x108:0x106)));
   if(code===4)assert.equal(parse(failedFile(operation,code,0)).fileProblem.line,0);
   else assert.throws(()=>parse(failedFile(operation,code,0)));
   for(const [index,value] of [[0,7],[2,0],[3,2],[16,1],[20,1],[22,1],[23,1]]){
    const altered=bad.slice();altered[index]=value;assert.throws(()=>parse(altered));
   }
  }
  const wrongProtocol=failedFile(operation,8,3,0x102);
  if(load)assert.throws(()=>parse(wrongProtocol));
  else assert.deepEqual(parse(wrongProtocol).fileProblem,{code:8,line:3,reason:'Protocol mismatch'});
  for(const [code,line] of [[0,1],[8,0],[8,3],[9,3],[255,1]])assert.throws(()=>parse(failedFile(operation,code,line)));
 });
 test('RFID v9 fallback for '+name+' never repeats START and caches only accepted replies',async()=>{
  const request=load?{operation:name,name:'Old.rfid'}:{operation:name,name:'Old.rfid',protocol:0,data:new Uint8Array(5)};
  for(const failure of [3,4,1,undefined,'invalid','late']){
   const calls=[];
   const s=new RfidSession(linkWith(async(_,op,p)=>{
    if(op===0x20){calls.push('start');return ticket();}
    assert.equal(op,0x21);assert.deepEqual(p.slice(0,4),ticket());calls.push(p[4]??1);
    if(p[4]===9){
     if(failure==='invalid')return fileFrame(success(),1,3);
     if(failure==='late'&&calls.length===2)return fileFrame(success());
     throw Object.assign(Error('refused'),{deviceStatus:failure==='late'?4:failure});
    }
    return load?displayFrame(success()):success();
   }),{fileDiagnostics:true});
   s.catalog=parseRfidCatalog(activityCatalog());
   if([3,4].includes(failure)){
    for(let i=0;i<2;i++){
     await s.start(request);assert.equal((await s.status()).brief,load?'Verified':'');
    }
    assert.deepEqual(calls,['start',9,load?7:1,'start',load?7:1]);
   }else{
    if(failure==='late'){await s.start(request);assert.equal((await s.status()).stage,7);}
    await s.start(request);await assert.rejects(s.status());assert.ok(s.attempted);
    assert.deepEqual(calls,failure==='late'?['start',9,'start',9]:['start',9]);
   }
   s.dispose();
  }
 });
}
test('RFID v9 exposes the original issue and line without sending the pending edit again',async()=>{
 let operation;const starts=[];
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return activityCatalog();
  if(op===0x20){operation=p[1];starts.push(operation);return ticket();}
  assert.equal(op,0x21);
  if(operation===19)return reportFrame(19,'RFID  Indala26\nLegacy I40134 converted');
  assert.deepEqual([...p],[7,0,0,0,9]);
  return operation===4?failedFile(4,1,3):starts.length===3?failedFile(8,7,512):failedFile(8,8,5,0x102);
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  get('name').value='Old.rfid';get('protocol').value='0';get('hex').value='0000000000';
  for(const [action,message] of [['load',/Legacy I40134 conversion required · Line 3/],['edit',/Embedded NUL · Line 512/],
    ['edit',/Protocol mismatch · Line 5/]]){
   get('edit-confirm').checked=true;get(action).onclick();await turn();
   assert.match(get('status').textContent,message);assert.equal(get('hex').value,'0000000000');
   assert.ok(!get('edit-confirm').checked&&!get('inspect-failure').hidden);
   get('inspect-failure').onclick();await turn();
   assert.match(get('detail').textContent,/Old\.rfid\nRFID  Indala26\nLegacy I40134 converted/);
   assert.ok(get('inspect-failure').hidden);assert.equal(get('name').value,'Old.rfid');
  }
  assert.deepEqual(starts,[4,19,8,19,8,19]);
  get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID load and edit explain file failures without replacing the editor or repeating a mutation',async()=>{
 let operation,error,attempts=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return catalogBytes();
  if(op===0x20){
   operation=p[1];attempts++;
   if(operation===19){
    assert.equal(p[0],2);assert.equal(new TextDecoder().decode(p.slice(12)),'Old.rfid');
   }
   return ticket();
  }
  assert.equal(op,0x21);
  if(operation===19)return reportFrame(19,'RFID  Indala26\nLegacy I40134 converted');
  const bad=frame({operation,stage:9,record:false});new DataView(bad.buffer).setInt32(8,error,true);
  return bad;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();
  get('name').value='Old.rfid';get('protocol').value='0';get('hex').value='0000000000';
  for(const [code,message] of [[0x106,/Unsupported RFID file version or protocol/],[0x108,/Invalid RFID file\./],
   [0x104,/Expected 1 to 512 bytes/],[0x105,/RFID file not found/]]){
   error=code;
   for(const action of ['load','edit']){
    const expected=attempts+1;
    get('edit-confirm').checked=true;get(action).onclick();await turn();
    assert.equal(attempts,expected);assert.equal(operation,action==='load'?4:8);
    assert.match(get('status').textContent,message);assert.equal(get('hex').value,'0000000000');
    assert.equal(get('name').value,'Old.rfid');assert.ok(!get('edit-confirm').checked);
    const inspect=get('inspect-failure');
    assert.equal(inspect.hidden,code===0x105);
    get('name').value='Changed.rfid';get('name').oninput();
    inspect.onclick();await turn();
    assert.equal(attempts,expected+Number(code!==0x105));assert.equal(inspect.hidden,true);
    assert.equal(get('name').value,'Changed.rfid');assert.equal(get('hex').value,'0000000000');
    if(code!==0x105){
     assert.equal(operation,19);assert.match(get('detail').textContent,/Old\.rfid\nRFID  Indala26\nLegacy I40134 converted/);
    }
    get('name').value='Old.rfid';
   }
  }
  get('close').onclick();await done;
 }finally{env.restore();}
});
for(const scoped of [false,true])test('RFID rejects a page outside its selection, then releases and browses again, scoped '+scoped,async()=>{
 let starts=0,stops=0;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return scoped?Uint8Array.from([2,26,...catalog.flatMap(e=>
    [e.id,e.size,1,3,...new TextEncoder().encode(e.name),0])]):catalogBytes();
  if(op===0x20){
   assert.equal(p[0],scoped?2:1);assert.equal(p[1],5);starts++;return ticket();
  }
  assert.deepEqual(p,ticket());
  if(op===0x22){stops++;return Uint8Array.of(0);}
  assert.equal(op,0x21);
  if(starts===2){
   const invalid=frame({operation:5,record:false,files:[scoped?'assets':'Mixed.RFID']});
   invalid[20]=Number(scoped);return invalid;
  }
  return frame({operation:5,record:false,files:[starts===1?'First.rfid':'Fresh.rfid']});
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('list').onclick();await turn();
  const original=get('files').children[0];
  assert.match(original.textContent,/First\.rfid/);
  get('name').value='Draft.rfid';get('hex').value='0102030405';
  get('list').onclick();await turn();
  assert.match(get('status').textContent,/Invalid RFID.*Use Stop/);
  assert.equal(get('files').children[0],original);
  assert.equal(get('list').disabled,true);assert.equal(get('stop').disabled,false);
  get('list').onclick();await get('stop').onclick();await turn();
  assert.equal(starts,2);assert.equal(stops,1);
  assert.equal(get('files').children[0],original);
  assert.equal(get('name').value,'Draft.rfid');assert.equal(get('hex').value,'0102030405');
  assert.doesNotMatch(get('status').textContent,/Use Stop|Completed/);
  assert.equal(get('list').disabled,false);assert.equal(get('stop').disabled,true);
  get('list').onclick();await turn();assert.equal(starts,3);
  assert.match(get('files').children[0].textContent,/Fresh\.rfid/);
  get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID browser commits folder and file names only on success, restores parents and ignores stale rows',async()=>{
 const starts=[];let fail=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return Uint8Array.from([2,26,...catalog.flatMap(e=>[e.id,e.size,1,3,...new TextEncoder().encode(e.name),0])]);
  if(op===0x20){
   assert.equal(p[0],2);
   const read=b=>new TextDecoder().decode(b);
   starts.push([p[1],read(p.subarray(12+p[8],12+p[8]+p[9])),read(p.subarray(12+p[8]+p[9]))]);
   return ticket();
  }
  assert.equal(op,0x21);
  const [operation,name,folder]=starts.at(-1);
  if(operation===4){
   assert.deepEqual([...p],[7,0,0,0,9]);
   return fileFrame(briefFrame(frame({operation}),'Variant  EM4100/64'));
  }
  if(fail){
   const bad=frame({operation,stage:9,record:false});new DataView(bad.buffer).setInt32(8,0x105,true);
   return bad;
  }
  const rows=folder===''?['Box']:folder==='Box'?(name?['Z.rfid']:['Café']):['X.rfid'];
  const b=frame({operation:5,record:false,files:rows});
  b[20]=Number(folder===''||(folder==='Box'&&!name));b[23]=Number(folder==='Box'&&!name);
  return b;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  await turn();get('list').onclick();await turn();
  const first=get('files').children[0];
  assert.equal(first.textContent,'Folder · Box');assert.ok(get('parent').disabled);
  get('name').value='Original.rfid';get('delete-confirm').checked=true;
  fail=true;first.onclick();await turn();assert.match(get('status').textContent,/Folder not found/);
  assert.equal(get('folder').textContent,'/sdcard/rfid');assert.equal(get('name').value,'Original.rfid');
  assert.equal(get('files').children[0],first);assert.ok(!get('delete-confirm').checked);
  fail=false;first.onclick();await turn();assert.equal(get('folder').textContent,'/sdcard/rfid/Box');
  assert.equal(get('name').value,'');assert.ok(!get('parent').disabled&&!get('next').disabled);
  first.onclick();await turn();assert.equal(starts.length,3);
  get('next').onclick();await turn();assert.deepEqual(starts.at(-1),[5,'Café','Box']);
  get('prev').onclick();await turn();get('files').children[0].onclick();await turn();
  assert.equal(get('folder').textContent,'/sdcard/rfid/Box/Café');assert.ok(get('prev').disabled);
  get('files').children[0].onclick();await turn();assert.deepEqual(starts.at(-1),[4,'X.rfid','Box/Café']);
  assert.equal(get('name').value,'X.rfid');
  assert.equal(get('size').textContent,'P00 · 5 data bytes\nVariant  EM4100/64');
  assert.equal(get('file-target').textContent,'Edit or delete · /sdcard/rfid/Box/Café/X.rfid · Last confirmed protocol P00');
  get('parent').onclick();await turn();assert.deepEqual(starts.at(-1),[5,'','Box']);
  assert.equal(get('name').value,'');assert.ok(get('file-target').hidden);
  get('name').value='X.rfid';get('name').oninput();
  assert.equal(get('file-target').textContent,'Edit or delete · /sdcard/rfid/Box/X.rfid');
  get('root').onclick();await turn();assert.deepEqual(starts.at(-1),[5,'','']);
  assert.ok(get('root').disabled);
  get('close').onclick();await done;assert.equal(get('size').textContent,'');
 }finally{env.restore();}
});
test('RFID parent restores each cursor on success and refocuses only a matching folder',async()=>{
 const starts=[];let fail=false,replaced=false;
 const env=dom(async(_,op,p)=>{
  if(op===0x23)return Uint8Array.from([2,26,...catalog.flatMap(e=>[e.id,e.size,1,3,...new TextEncoder().encode(e.name),0])]);
  if(op===0x20){
   assert.equal(p[0],2);assert.equal(p[1],5);
   const read=b=>new TextDecoder().decode(b);
   starts.push([read(p.subarray(12,12+p[9])),read(p.subarray(12+p[9]))]);
   return ticket();
  }
  assert.equal(op,0x21);
  const [name,folder]=starts.at(-1);
  if(fail){
   const bad=frame({operation:5,stage:9,record:false});
   new DataView(bad.buffer).setInt32(8,0x105,true);return bad;
  }
  const rows=folder==='Records/Café'?[]:name?
   (folder?['B.rfid','Café']:replaced?['Other.rfid']:['Records']):[folder?'A.rfid':'First.rfid'];
  const b=frame({operation:5,record:false,files:rows});
  b[20]=!name?0:folder?2:replaced?0:1;
  b[23]=Number(!name&&!!rows.length);
  return b;
 });
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=n=>d.querySelector('[data-'+n+']');
  const click=async n=>{assert.ok(!get(n).disabled,n);get(n).onclick();await turn();};
  const enter=async i=>{get('files').children[i].onclick();await turn();};
  await turn();await click('list');await click('next');await enter(0);
  assert.deepEqual(starts.at(-1),['','Records']);
  await click('next');await enter(1);
  assert.deepEqual(starts.at(-1),['','Records/Café']);assert.ok(get('prev').disabled);
  fail=true;await click('parent');assert.deepEqual(starts.at(-1),['A.rfid','Records']);
  assert.match(get('status').textContent,/Folder not found/);
  assert.equal(get('folder').textContent,'/sdcard/rfid/Records/Café');
  fail=false;await click('parent');assert.deepEqual(starts.at(-1),['A.rfid','Records']);
  assert.ok(get('files').children[1].focused&&!get('prev').disabled);
  await click('prev');assert.deepEqual(starts.at(-1),['','Records']);
  replaced=true;await click('parent');assert.deepEqual(starts.at(-1),['First.rfid','']);
  assert.ok(!get('files').children[0].focused&&!get('prev').disabled);
  replaced=false;await click('prev');await click('next');await enter(0);await click('root');
  assert.deepEqual(starts.at(-1),['','']);assert.ok(get('parent').disabled&&get('prev').disabled);
  get('close').onclick();await done;
 }finally{env.restore();}
});
test('RFID catalog labels keep the canonical name and legacy fallback is read only',async()=>{
 const bytes=Uint8Array.from([2,26,...catalog.flatMap(entry=>{
  const label=entry.id?[]:[...new TextEncoder().encode('Lab '+entry.name)];
  return [entry.id,entry.size,1,3,...new TextEncoder().encode(entry.name),label.length,...label];
 })]);
 const parsed=parseRfidCatalog(bytes);
 assert.equal(parsed[0].label,'Lab P00');assert.equal(parsed[0].name,'P00');assert.equal(parsed[1].label,'P01');
 for(let n=0;n<bytes.length;n++)assert.throws(()=>parseRfidCatalog(bytes.slice(0,n)));
 for(const [index,value] of [[9,40],[10,0],[16,88]]){
  const bad=bytes.slice();bad[index]=value;assert.throws(()=>parseRfidCatalog(bad));
 }
 const calls=[];
 const s=session(async(_,op,p)=>{
  assert.equal(op,0x23);calls.push(p);
  if(p)throw Object.assign(Error('old device'),{deviceStatus:4});
  return catalogBytes();
 });
 assert.deepEqual(await s.loadCatalog({labels:true}),catalog);
 assert.deepEqual(calls,[Uint8Array.of(2),undefined]);s.dispose();
 const env=dom(async(_,op,p)=>{assert.equal(op,0x23);assert.deepEqual([...p],[2]);return bytes;});
 try{
  const done=showRfidNative(env.link),d=env.body.children[0],get=name=>d.querySelector('[data-'+name+']');
  await turn();assert.equal(get('protocol').children[0].textContent,'Lab P00');
  get('protocol').value='0';get('protocol').onchange();assert.match(get('size').textContent,/Lab P00/);
  get('close').onclick();await done;
 }finally{env.restore();}
});
