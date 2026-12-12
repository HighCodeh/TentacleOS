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
import {pickFile} from '../src/file_picker.mjs';
class Element {
 constructor(){this.children=[];this.listeners={};this.nodes=new Map();this.hidden=false;this.disabled=false;}
 append(...items){this.children.push(...items);}
 replaceChildren(...items){this.children=items;}
 get childElementCount(){return this.children.length;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 querySelectorAll(){return ['[data-up]','[data-prev]','[data-next]','[data-retry]'].map(selector=>this.querySelector(selector));}
 addEventListener(name,callback){this.listeners[name]=callback;}
 showModal(){}
 close(){this.listeners.close?.();}
 remove(){this.removed=true;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function documentFixture(){
 const previous=globalThis.document;const body=new Element();
 globalThis.document={body,createElement:()=>new Element()};
 return {body,restore:()=>{globalThis.document=previous;}};
}
function list(entries,hasMore=false){
 const output=[Number(hasMore),entries.length,0];
 for(const [name,directory] of entries){const bytes=new TextEncoder().encode(name);output.push(directory?1:0,10,0,0,0,bytes.length,...bytes);}
 return Uint8Array.from(output);
}
test('shared picker switches SD/flash sources, resets pagination and bounds parent navigation',async()=>{
 const doc=documentFixture(),calls=[];
 try{
  const link={command:async(_cat,_op,data)=>{
   const path=new TextDecoder().decode(data.subarray(5)),skip=new DataView(data.buffer).getUint32(1,true);calls.push([path,skip]);
   if(path==='/sdcard/ir')return list([['nested',true],['notes.txt',false]]);
   if(path==='/sdcard/ir/nested')return list([['Mine.ir',false]]);
   assert.equal(path,'/assets/ir');return skip?list([['audio.ir',false]]):list([['tv.ir',false]],true);
  }};
  const result=pickFile(link,{root:'/sdcard/ir',extensions:['.ir'],sources:[{root:'/sdcard/ir',label:'microSD'},{root:'/assets/ir',label:'Built-in'}]});
  const dialog=doc.body.children[0];await turn();
  assert.equal(dialog.querySelector('[data-up]').disabled,true);
  const items=dialog.querySelector('.picker-items');assert.equal(items.children.length,1);
  items.children[0].onclick();await turn();assert.equal(dialog.querySelector('[data-up]').disabled,false);
  const source=dialog.querySelector('.picker-source select');source.value='/assets/ir';source.onchange();await turn();
  assert.equal(dialog.querySelector('[data-up]').disabled,true);
  dialog.querySelector('[data-next]').onclick();await turn();
  assert.equal(dialog.querySelector('[data-prev]').disabled,false);
  source.value='/sdcard/ir';source.onchange();await turn();assert.equal(dialog.querySelector('[data-prev]').disabled,true);
  source.value='/assets/ir';source.onchange();await turn();
  items.children[0].onclick();assert.equal((await result).path,'/assets/ir/tv.ir');assert.equal(dialog.removed,true);
  assert.deepEqual(calls,[['/sdcard/ir',0],['/sdcard/ir/nested',0],['/assets/ir',0],['/assets/ir',1],['/sdcard/ir',0],['/assets/ir',0]]);
 }finally{doc.restore();}
});
test('closing a loading picker waits for the in-flight command and ignores its results',async()=>{
 const doc=documentFixture();let complete,settled=false;
 try{
  const result=pickFile({command:()=>new Promise(resolve=>complete=resolve)}).then(value=>{settled=true;return value;});
  const dialog=doc.body.children[0];assert.equal(dialog.querySelector('.picker-source select').disabled,true);
  dialog.querySelector('header button').onclick();await turn();assert.equal(settled,false);
  complete(list([['late.ir',false]]));assert.equal(await result,null);
  assert.equal(dialog.querySelector('.picker-items').children.length,0);
 }finally{doc.restore();}
});
test('a failed SD listing leaves source selection usable for built-in libraries',async()=>{
 const doc=documentFixture();let calls=0;
 try{
  const result=pickFile({command:async()=>{if(++calls===1)throw new Error('microSD unavailable');return list([['tv.ir',false]]);}},{root:'/sdcard/ir',sources:[{root:'/sdcard/ir',label:'SD'},{root:'/assets/ir',label:'Flash'}]});
  const dialog=doc.body.children[0];await turn();
  const source=dialog.querySelector('.picker-source select');assert.equal(source.disabled,false);
  assert.equal(dialog.querySelector('.picker-status').textContent,'microSD unavailable');
  source.value='/assets/ir';source.onchange();await turn();dialog.querySelector('.picker-items').children[0].onclick();
  assert.equal((await result).path,'/assets/ir/tv.ir');
 }finally{doc.restore();}
});

test('failed source switch removes old rows rather than opening them under the new root',async()=>{
 const doc=documentFixture();let calls=0;
 try{
  const result=pickFile({command:async()=>{if(++calls>1)throw new Error('Assets unavailable');return list([['user.ir',false]]);}},{root:'/sdcard/ir',sources:[{root:'/sdcard/ir',label:'SD'},{root:'/assets/ir',label:'Flash'}]});
  const dialog=doc.body.children[0];await turn();assert.equal(dialog.querySelector('.picker-items').children.length,1);
  const source=dialog.querySelector('.picker-source select');source.value='/assets/ir';source.onchange();await turn();
  assert.equal(dialog.querySelector('.picker-items').children.length,0);
  assert.equal(dialog.querySelector('.picker-path').textContent,'/assets/ir');
  dialog.querySelector('header button').onclick();assert.equal(await result,null);
 }finally{doc.restore();}
});


test('failed first page can retry without changing folder or duplicating an in-flight request',async()=>{
 const doc=documentFixture();let calls=0,release;
 try{
 const result=pickFile({command:async()=>{if(++calls===1)throw Error('SD busy');return new Promise(resolve=>release=resolve);}},{root:'/sdcard/ir'});
 const dialog=doc.body.children[0];await turn();const retry=dialog.querySelector('[data-retry]');
 assert.equal(retry.hidden,false);assert.equal(retry.disabled,false);
 retry.onclick();retry.onclick();await turn();assert.equal(calls,2);
 release(list([['capture.ir',false]]));await turn();assert.equal(retry.hidden,true);
 dialog.querySelector('.picker-items').children[0].onclick();assert.equal((await result).path,'/sdcard/ir/capture.ir');
 }finally{doc.restore();}
});
test('disconnect closes picker and ignores late errors without retaining event listeners',async()=>{
 const doc=documentFixture();let reject,removed=0;
 const link=new EventTarget(),remove=link.removeEventListener.bind(link);link.removeEventListener=(...args)=>{removed++;remove(...args);};
 link.command=()=>new Promise((_,failure)=>reject=failure);
 try{
 const result=pickFile(link),dialog=doc.body.children[0];link.dispatchEvent(new Event('disconnected'));
 const status=dialog.querySelector('.picker-status').textContent;
 reject(Error('late transport failure'));assert.equal(await result,null);assert.equal(removed,1);
 assert.equal(dialog.removed,true);assert.equal(dialog.querySelector('.picker-status').textContent,status);
 dialog.querySelector('[data-retry]').onclick();await turn();assert.equal(removed,1);
 }finally{doc.restore();}
});


test('tool restrictions explain unavailable entries and prevent selecting or entering them',async()=>{
 const doc=documentFixture();let calls=0;
 try{
 const result=pickFile({command:async()=>{calls++;return list([['nested',true],['long.sub',false],['ok.sub',false]]);}},{root:'/sdcard/subghz',unavailable:entry=>entry.directory?'Root files only':entry.name==='long.sub'?'Name too long':''});
 const dialog=doc.body.children[0];await turn();const rows=dialog.querySelector('.picker-items').children;
 assert.equal(rows[0].disabled,true);assert.equal(rows[0].children[1].textContent,'Root files only');assert.equal(rows[1].title,'Name too long');
 rows[0].onclick();rows[1].onclick();await turn();assert.equal(calls,1);
 rows[2].onclick();assert.equal((await result).path,'/sdcard/subghz/ok.sub');
 }finally{doc.restore();}
});

test('picker disables Next on a final nonempty filtered page',async()=>{
 const doc=documentFixture();let calls=0;
 try{
  const pending=pickFile({command:async()=>{calls++;return list([['notes.txt',false]]);}},{extensions:['.lua']});
  const dialog=doc.body.children[0];await turn();
  assert.equal(dialog.querySelector('.picker-items').childElementCount,0);
  assert.equal(dialog.querySelector('[data-next]').disabled,true);
  dialog.querySelector('[data-next]').onclick();await turn();assert.equal(calls,1);
  dialog.querySelector('header button').onclick();assert.equal(await pending,null);
 }finally{doc.restore();}
});
