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
import {parseTimePreferences,parseTimeCatalog,TimePreferencesSession,showTimePreferences} from '../src/time_preferences.mjs';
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

function status({flags=61,region=1,zone=1,ticket=0,completed=0,error=0,local='2030-03-17 14:46:40'}={}){
 const bytes=new Uint8Array(68),view=new DataView(bytes.buffer);bytes.set([1,flags,region,zone]);
 view.setUint32(4,ticket,true);view.setUint32(8,completed,true);view.setInt32(12,error,true);
 bytes.set(new TextEncoder().encode(local),28);return bytes;
}
function catalog(kind,offset=0){
 const values=kind?[{id:0,region:0,name:'Etc/UTC'},{id:1,region:1,name:'America/Sao_Paulo'}]:[{id:0,region:0,name:'Worldwide'},{id:1,region:1,name:'South America'}];
 const entries=values.slice(offset),data=[1,kind,values.length,offset,entries.length];
 for(const entry of entries){const name=new TextEncoder().encode(entry.name);data.push(entry.id,entry.region,name.length,...name);}
 return Uint8Array.from(data);
}
function source(handler=async()=>status()){
 const link=new EventTarget();link.connected=true;link.calls=[];
 link.command=async(category,operation,payload)=>{assert.equal(category,0x17);link.calls.push([operation,new Uint8Array(payload)]);return operation===4?catalog(payload[0],payload[1]):handler(operation,payload);};
 return link;
}

test('clock settings strictly decode sliced status and regional catalog bounds',()=>{
 const storage=new Uint8Array(76);storage.set(status(),3);assert.equal(parseTimePreferences(storage.subarray(3,71)).localTime,'2030-03-17 14:46:40');
 assert.equal(parseTimePreferences(status({error:-7})).error,-7);
 for(const modify of [b=>b[0]=2,b=>b[1]=128,b=>b[67]=1,b=>b[28]=255]){const bytes=status();modify(bytes);assert.throws(()=>parseTimePreferences(bytes));}
 for(const local of ['2030-02-30 14:00:00','2030-13-01 00:00:00','2030-01-01 25:00:00'])assert.throws(()=>parseTimePreferences(status({local})));
 assert.throws(()=>parseTimePreferences(new Uint8Array(67)));
 assert.deepEqual(parseTimeCatalog(catalog(1),1,0).items.map(x=>x.name),['Etc/UTC','America/Sao_Paulo']);
 for(const modify of [b=>b[0]=2,b=>b[1]=0,b=>b[3]=1,b=>b[4]=9,b=>b[5]=1,b=>b[7]=41,b=>b[8]=0]){const bytes=catalog(1);modify(bytes);assert.throws(()=>parseTimeCatalog(bytes,1,0));}
 assert.throws(()=>parseTimeCatalog(catalog(1).subarray(0,10),1,0));
});

test('clock preferences save once and wait for the matching persistence ticket',async()=>{
 let polls=0;const link=source(async(op,payload)=>{
  if(op===2){assert.deepEqual(payload,Uint8Array.of(1,0,0,0));return status({ticket:1,flags:63});}
  if(++polls===1)return status();return status({ticket:1,completed:1,flags:33,region:0,zone:0});
 });
 const session=new TimePreferencesSession(link,{wait:async()=>{}});await session.load();
 const final=await session.update({automatic:false,region:0,zone:0});assert.equal(final.completed,1);assert.equal(final.automatic,false);
 assert.equal(link.calls.filter(([op])=>op===2).length,1);await session.close();
});

test('clock save failures invalidate writes until a fresh status, without replay',async()=>{
 let calls=0;const link=source(async op=>op===2?status({ticket:2,completed:2,error:0x101}):status());
 const session=new TimePreferencesSession(link);await session.load();await assert.rejects(session.update({automatic:true,region:1,zone:1}),/failed/);
 assert.equal(session.state,null);await assert.rejects(session.update({automatic:true,region:1,zone:1}),/Read/);
 await session.read();assert.ok(session.state.ready);assert.equal(link.calls.filter(([op])=>op===2).length,1);await session.close();
});

for(const operation of ['load','save','sync'])test('clock disconnect drains '+operation+' and cannot resume after reconnect',async()=>{
 let release,blocked=false;const link=source(op=>blocked?new Promise(resolve=>release=resolve):Promise.resolve(status()));
 const session=new TimePreferencesSession(link,{wait:async()=>{}});
 if(operation!=='load')await session.load();blocked=true;
 const work=operation==='load'?session.load():operation==='save'?session.update({automatic:true,region:1,zone:1}):session.synchronize();
 await turn();link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
 let closed=false;const closing=session.close().then(()=>closed=true);await turn();assert.equal(closed,false);
 release(status({ticket:1,completed:1}));await assert.rejects(work,/ended/);await closing;
 const count=link.calls.length;await assert.rejects(session.read(),/ended/);assert.equal(link.calls.length,count);
});

test('closing clock settings drains accepted save and does not poll or resend',async()=>{
 let release;const link=source(op=>op===2?new Promise(resolve=>release=resolve):Promise.resolve(status()));
 const session=new TimePreferencesSession(link);await session.load();const work=session.update({automatic:true,region:1,zone:1});await turn();
 const count=link.calls.length,closing=session.close();release(status({ticket:1,flags:63}));await assert.rejects(work,/ended/);await closing;assert.equal(link.calls.length,count);
});

test('clock settings dialog is passive, preserves drafts during refresh and saves explicit selections',async t=>{
 t.mock.timers.enable({apis:['setTimeout']});
 let writes=0,reads=0;const link=source(async op=>{if(op===2){writes++;return status({ticket:1,completed:1,flags:33,region:0,zone:0});}reads++;return status({local:reads>1?'2030-03-17 14:46:41':'2030-03-17 14:46:40'});});
 const env=fixture(link.command);env.link=link;
 try{
  const done=showTimePreferences(link),dialog=env.body.children[0];await turn();assert.equal(writes,0);
  dialog.querySelector('[data-auto]').checked=false;dialog.querySelector('[data-region]').value='0';dialog.querySelector('[data-zone]').value='0';
  t.mock.timers.tick(1000);await turn();assert.equal(reads,2);
  assert.equal(dialog.querySelector('[data-local]').textContent,'2030-03-17 14:46:41');
  assert.equal(dialog.querySelector('[data-auto]').checked,false);assert.equal(dialog.querySelector('[data-region]').value,'0');assert.equal(dialog.querySelector('[data-zone]').value,'0');
  await dialog.querySelector('[data-save]').onclick();assert.equal(writes,1);assert.equal(dialog.querySelector('[data-status]').textContent,'Clock preferences saved.');
  dialog.querySelector('[data-close]').onclick();await done;assert.ok(dialog.removed);
 }finally{env.restore();}
});

test('clock dialog disconnect discards late catalog and keeps navigation blocked until drain',async()=>{
 let release;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{let finished=false;const done=showTimePreferences(env.link).then(()=>finished=true),dialog=env.body.children[0];await turn();env.link.dispatchEvent(new Event('disconnected'));await turn();assert.equal(finished,false);release(catalog(0));await done;assert.equal(dialog.querySelector('[data-local]').textContent,undefined);assert.ok(dialog.removed);}finally{env.restore();}
});

test('clock catalog rejects unknown selected zones and save rejects selections before transport',async()=>{
 const link=source(async()=>status({zone:99})),session=new TimePreferencesSession(link);await assert.rejects(session.load(),/missing/);assert.equal(session.state,null);await session.close();
 const good=new TimePreferencesSession(source());await good.load();await assert.rejects(good.update({automatic:true,region:255,zone:1}),/valid/);await good.close();
});
