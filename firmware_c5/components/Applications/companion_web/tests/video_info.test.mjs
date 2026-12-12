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
import {parseVideoInfo,showVideoInfo} from '../src/video_info.mjs';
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
function metadata(){const bytes=new Uint8Array(210);bytes.set(new TextEncoder().encode('<video title>'));const view=new DataView(bytes.buffer);view.setUint32(200,125,true);view.setUint16(204,1920,true);view.setUint16(206,1080,true);bytes[208]=1;bytes[209]=1;return bytes;}
test('video metadata validates fixed fields and decodes dimensions',()=>{
 const data=parseVideoInfo(metadata());assert.equal(data.title,'<video title>');assert.equal(data.seconds,125);assert.equal(data.width,1920);assert.equal(data.height,1080);assert.equal(data.codec,'H.264');assert.equal(data.audio,true);
 assert.throws(()=>parseVideoInfo(new Uint8Array(209)));
 for(const offset of [208,209]){const bad=metadata();bad[offset]=255;assert.throws(()=>parseVideoInfo(bad));}
 const bad=metadata();bad.fill(65,0,64);assert.throws(()=>parseVideoInfo(bad));
});
for(const root of ['/sdcard','/assets'])test(`video dialog is read-only and renders ${root} title as text`,async()=>{
 const env=fixture(async(cat,op,path)=>{assert.equal(cat,10);assert.equal(op,0x15);assert.equal(new TextDecoder().decode(path),root+'/test.mp4');return metadata();});
 try{const done=showVideoInfo(env.link,{path:root+'/test.mp4',name:'test.mp4'});await turn();const dialog=env.body.children[0];assert.equal(dialog.querySelector('[data-fields]').children[0].children[1].textContent,'<video title>');assert.equal(dialog.querySelector('[data-status]').textContent,root==='/assets'?'Information read from internal assets':'Information read from microSD');dialog.querySelector('[data-close]').onclick();await done;assert.ok(dialog.removed);}finally{env.restore();}
});
test('cancel waits for read and suppresses late data',async()=>{
 let release;const env=fixture(()=>new Promise(resolve=>release=resolve));
 try{const done=showVideoInfo(env.link,{path:'/sdcard/test.mp4'});const dialog=env.body.children[0];dialog.querySelector('[data-close]').onclick();assert.ok(dialog.open);release(metadata());await done;assert.ok(dialog.removed);assert.equal(dialog.querySelector('[data-fields]').children.length,0);}finally{env.restore();}
});
test('disconnect suppresses late failure',async()=>{
 let reject;const env=fixture(()=>new Promise((_,r)=>reject=r));
 try{const done=showVideoInfo(env.link,{path:'/sdcard/test.mp4'});const dialog=env.body.children[0];env.link.dispatchEvent(new Event('disconnected'));reject(Error('late failure'));await done;assert.ok(dialog.removed);assert.notEqual(dialog.querySelector('[data-status]').textContent,'late failure');}finally{env.restore();}
});

test('cover URL is released when closing and close waits for an image read',async()=>{
 const originalCreate=URL.createObjectURL,originalRevoke=URL.revokeObjectURL;const revoked=[];
 URL.createObjectURL=()=> 'blob:test-cover';URL.revokeObjectURL=url=>revoked.push(url);
 let release;const env=fixture(async(cat,op)=>{
  if(op===0x15)return metadata();
  if(op===0x16){const b=new Uint8Array(9),v=new DataView(b.buffer);b[0]=2;v.setUint32(1,100,true);v.setUint32(5,45,true);return b;}
  return new Promise(resolve=>release=resolve);
 });
 const image=()=>{const b=new Uint8Array(45),v=new DataView(b.buffer);b.set([137,80,78,71,13,10,26,10]);v.setUint32(8,13);v.setUint32(12,0x49484452);v.setUint32(16,64);v.setUint32(20,64);v.setUint32(37,0x49454e44);return b;};
 try{
  const done=showVideoInfo(env.link,{path:'/sdcard/test.mp4'});await turn();const d=env.body.children[0];
  const loading=d.querySelector('[data-load-cover]').onclick();await turn();release(image());await loading;
  assert.equal(d.querySelector('[data-image]').src,'blob:test-cover');assert.equal(d.querySelector('[data-cover]').hidden,false);
  d.querySelector('[data-close]').onclick();await done;assert.deepEqual(revoked,['blob:test-cover']);
  const done2=showVideoInfo(env.link,{path:'/sdcard/test.mp4'});await turn();const d2=env.body.children[1];
  const loading2=d2.querySelector('[data-load-cover]').onclick();await turn();d2.querySelector('[data-close]').onclick();assert.ok(d2.open);
  release(image());await loading2;await done2;assert.ok(d2.removed);assert.deepEqual(revoked,['blob:test-cover']);
 }finally{env.restore();URL.createObjectURL=originalCreate;URL.revokeObjectURL=originalRevoke;}
});

for(const [seconds,expected] of [[0,'Unknown'],[59,'0:59'],[3599,'59:59'],[3600,'1:00:00'],[7384,'2:03:04']]){
 test(`video dialog duration follows native hours format for ${seconds} seconds`,async()=>{
  const bytes=metadata();new DataView(bytes.buffer).setUint32(200,seconds,true);
  const env=fixture(async()=>bytes);
  try{const done=showVideoInfo(env.link,{path:'/sdcard/test.mp4'});await turn();const dialog=env.body.children[0];const row=dialog.querySelector('[data-fields]').children.find(row=>row.children[0].textContent==='Duration');assert.equal(row.children[1].textContent,expected);dialog.querySelector('[data-close]').onclick();await done;}finally{env.restore();}
 });
}

for(const outcome of ['success','error'])test(`queued browser close releases video dialog after ${outcome}`,async()=>{
 const env=fixture(async()=>{if(outcome==='error')throw Error('Unreadable metadata');return metadata();});
 try{
  let settled=false;
  const done=showVideoInfo(env.link,{path:'/sdcard/test.mp4'}).then(()=>{settled=true;});
  await turn();
  const dialog=env.body.children[0];
  dialog.close=function(){if(this.open){this.open=false;setImmediate(()=>this.listeners.close?.());}};
  dialog.querySelector('[data-close]').onclick();
  assert.equal(dialog.open,false);assert.equal(settled,false);
  await done;assert.ok(dialog.removed);assert.equal(settled,true);
  const reopened=showVideoInfo(env.link,{path:'/sdcard/test.mp4'});
  await turn();env.body.children[1].querySelector('[data-close]').onclick();await reopened;
  assert.ok(env.body.children[1].removed);
 }finally{env.restore();}
});
