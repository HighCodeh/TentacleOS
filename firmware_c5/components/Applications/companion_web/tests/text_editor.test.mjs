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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
class Element{
 constructor(){this.nodes=new Map();this.events={};}
 querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
 addEventListener(key,fn){this.events[key]=fn;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.events.close?.();}}
 remove(){this.removed=true;}
 set value(text){this.text=text.replace(/\r\n?/g,'\n');}
 get value(){return this.text;}
 focus(){}
}
function fixture(uploadFile,text='abc',confirmAction=async()=>true){
 const d=new Element(),link=new EventTarget();link.connected=true;let records=0,loads=0;
 const ctx=vm.createContext({Blob,link,document:{createElement:()=>d,body:{append(){}}},run:fn=>fn(),confirmAction,uploadFile,record:()=>records++,loadFiles:async()=>loads++});
 vm.runInContext(source.slice(source.indexOf('function showEditor(path,text){'),source.indexOf('const logLines=[];')),ctx);
 ctx.showEditor('/sdcard/test.txt',text);return {d,link,records:()=>records,loads:()=>loads};
}
test('text save reports progress and only acknowledges completed upload',async()=>{
 const f=fixture(async(_,path,file,progress,cancelled)=>{assert.equal(path,'/sdcard/test.txt');assert.equal(await file.text(),'abc');assert.equal(cancelled(),false);progress(3,3);});
 await f.d.querySelector('#editor-save').onclick();assert.match(f.d.querySelector('#editor-status').textContent,/Saved/);assert.equal(f.records(),1);assert.equal(f.loads(),1);f.d.querySelector('#editor-close').onclick();assert.ok(f.d.removed);
});
for(const mode of ['close','escape','disconnect'])test('text save drains pending upload on '+mode,async()=>{
 let resolve,cancelled;
 const f=fixture((_,path,file,progress,isCancelled)=>{cancelled=isCancelled;return new Promise(done=>resolve=done);});
 const pending=f.d.querySelector('#editor-save').onclick();await new Promise(resolve=>setImmediate(resolve));assert.equal(f.d.querySelector('textarea').disabled,true);
 if(mode==='close')f.d.querySelector('#editor-close').onclick();
 else if(mode==='escape')f.d.events.cancel({preventDefault(){}});
 else{f.link.connected=false;f.link.dispatchEvent(new Event('disconnected'));}
 assert.equal(cancelled(),true);assert.equal(f.d.open,true);resolve();await pending;
 assert.ok(f.d.removed);assert.equal(f.records(),0);assert.equal(f.loads(),0);
});
test('text save errors stay in the editor and allow retry',async()=>{
 let tries=0;const f=fixture(async()=>{if(!tries++)throw Error('write timeout');});
 await f.d.querySelector('#editor-save').onclick();assert.match(f.d.querySelector('#editor-status').textContent,/Save failed: write timeout/);assert.equal(f.records(),0);assert.equal(f.d.querySelector('#editor-save').disabled,false);
 await f.d.querySelector('#editor-save').onclick();assert.equal(f.records(),1);f.d.querySelector('#editor-close').onclick();
});
test('text editor enforces encoded byte limit before sending',async()=>{
 const f=fixture(()=>{throw Error('must not upload');});f.d.querySelector('textarea').value='é'.repeat(32769);
 await f.d.querySelector('#editor-save').onclick();assert.match(f.d.querySelector('#editor-status').textContent,/64 KiB/);assert.equal(f.records(),0);f.d.querySelector('#editor-close').onclick();
});

test('text editor upload retains the UTF-8 BOM bytes',async()=>{
 const text='\ufeffprint("ação")\n',expected=new TextEncoder().encode(text);
 const f=fixture(async(_,path,file)=>{assert.deepEqual(new Uint8Array(await file.arrayBuffer()),expected);});
 f.d.querySelector('textarea').value=text;await f.d.querySelector('#editor-save').onclick();
 assert.equal(f.records(),1);f.d.querySelector('#editor-close').onclick();
});

for(const text of ['one\r\ntwo\r\n','one\rtwo\r','one\ntwo\n','one\r\ntwo\nthree\r','\ufeffone\r\ntwo'])test('unchanged text preserves original bytes '+JSON.stringify(text),async()=>{
 const f=fixture(async(_,path,file)=>{assert.deepEqual(new Uint8Array(await file.arrayBuffer()),new TextEncoder().encode(text));},text);
 await f.d.querySelector('#editor-save').onclick();assert.equal(f.records(),1);f.d.querySelector('#editor-close').onclick();
});
for(const ending of ['\r\n','\r','\n'])test('edited text preserves uniform line endings '+JSON.stringify(ending),async()=>{
 const f=fixture(async(_,path,file)=>{assert.equal(await file.text(),'first'+ending+'changed'+ending);},'first'+ending+'second'+ending);
 f.d.querySelector('textarea').value='first\nchanged\n';await f.d.querySelector('#editor-save').onclick();assert.equal(f.records(),1);f.d.querySelector('#editor-close').onclick();
});

for(const mode of ['close','disconnect'])test('late save confirmation cannot write after '+mode,async()=>{
 let decide,writes=0;
 const f=fixture(async()=>{writes++;},'abc',()=>new Promise(resolve=>decide=resolve));
 const pending=f.d.querySelector('#editor-save').onclick();
 if(mode==='close')f.d.querySelector('#editor-close').onclick();
 else{f.link.connected=false;f.link.dispatchEvent(new Event('disconnected'));}
 decide(true);await pending;
 assert.equal(writes,0);assert.equal(f.records(),0);assert.equal(f.d.removed,true);
});
