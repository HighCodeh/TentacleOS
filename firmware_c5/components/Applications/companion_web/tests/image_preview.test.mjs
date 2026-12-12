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
import {imagePreviewMime,showImagePreview} from '../src/image_preview.mjs';
const gif=Uint8Array.from(Buffer.from('R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAUwAOw==','base64'));
test('GIF header and complete frame are accepted',()=>assert.equal(imagePreviewMime(gif),'image/gif'));
test('GIF truncation and invalid dimensions are rejected before decoding',()=>{
 for(let end=0;end<gif.length;end++)assert.throws(()=>imagePreviewMime(gif.slice(0,end)));
 const bad=gif.slice();bad[6]=0;assert.throws(()=>imagePreviewMime(bad),/dimensions/);
 const frame=gif.indexOf(0x2c);const overflow=gif.slice();overflow[frame+5]=2;assert.throws(()=>imagePreviewMime(overflow),/dimensions/);
});
test('GIF frame and decoded canvas budgets are enforced',()=>{
 const start=gif.indexOf(0x2c),frame=gif.slice(start,-1),header=gif.slice(0,start);
 const many=new Uint8Array(header.length+129*frame.length+1);many.set(header);for(let i=0;i<129;i++)many.set(frame,header.length+i*frame.length);many[many.length-1]=0x3b;
 assert.throws(()=>imagePreviewMime(many),/budget/);
 const huge=many.slice();huge[6]=0;huge[7]=16;huge[8]=0;huge[9]=16;
 assert.throws(()=>imagePreviewMime(huge),/budget/);
});
test('non-raster content and oversized input are rejected',()=>{
 assert.throws(()=>imagePreviewMime(new TextEncoder().encode('<svg></svg>')));
 assert.throws(()=>imagePreviewMime(new Uint8Array(4*1024*1024+1)),/4 MiB/);
});
class Element{
 constructor(){this.nodes=new Map();this.children=[];this.listeners={};this.classList={add(){}};}
 querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
 append(child){this.children.push(child);}addEventListener(name,fn){this.listeners[name]=fn;}
 showModal(){}close(){this.listeners.close?.();}remove(){this.removed=true;}removeAttribute(name){delete this[name];}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(){
 const previous=globalThis.document,oldURL=globalThis.URL,body=new Element(),created=[],revoked=[];
 globalThis.document={body,createElement:()=>new Element()};globalThis.URL={createObjectURL:blob=>{created.push(blob);return 'blob:image';},revokeObjectURL:url=>revoked.push(url)};
 return {body,created,revoked,restore(){globalThis.document=previous;globalThis.URL=oldURL;}};
}
for(const end of ['close','disconnect','decode-error'])test(`image preview releases its blob after ${end}`,async()=>{
 const f=fixture(),link=new EventTarget();link.connected=true;link.command=async()=>gif;
 try{
  const pending=showImagePreview(link,{path:'/sdcard/picture.gif',size:gif.length});await turn();
  const dialog=f.body.children[0],image=dialog.querySelector('[data-image]');assert.equal(f.created.length,1);assert.equal(f.created[0].type,'image/gif');
  if(end==='decode-error'){image.onerror();assert.match(dialog.querySelector('[data-status]').textContent,/could not decode/);}
  if(end==='disconnect'){link.connected=false;link.dispatchEvent(new Event('disconnected'));}else dialog.querySelector('[data-close]').onclick();
  await pending;assert.equal(dialog.removed,true);assert.deepEqual(f.revoked,['blob:image']);assert.equal(image.src,undefined);assert.equal(image.onload,null);
 }finally{f.restore();}
});
for(const end of ['close','disconnect'])test(`pending image read drains after ${end} without decoding`,async()=>{
 const f=fixture(),link=new EventTarget();let reply,calls=0;link.connected=true;link.command=()=>{calls++;return new Promise(resolve=>reply=resolve);};
 try{
  const pending=showImagePreview(link,{path:'/assets/picture.gif',size:4000}),dialog=f.body.children[0];
  if(end==='disconnect'){link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;}else dialog.querySelector('[data-close]').onclick();
  assert.notEqual(dialog.removed,true);reply(new Uint8Array(3072));await pending;
  assert.equal(dialog.removed,true);assert.equal(calls,1);assert.equal(f.created.length,0);
 }finally{f.restore();}
});
test('oversized file starts no transfer or modal',async()=>{
 const f=fixture();try{await assert.rejects(showImagePreview({command(){throw Error('unexpected');}},{path:'/sdcard/huge.png',size:4194305}),/4 MiB/);assert.equal(f.body.children.length,0);}finally{f.restore();}
});

test('PNG/JPEG reuse the bounded cover validator and PNG rejects animation',()=>{
 const png=Uint8Array.from(Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jVfQAAAAASUVORK5CYII=','base64'));
 assert.equal(imagePreviewMime(png),'image/png');
 assert.throws(()=>imagePreviewMime(png.slice(0,-1)),/Truncated/);
 const animated=png.slice();animated.set([97,99,84,76],37);assert.throws(()=>imagePreviewMime(animated),/Animated PNG/);
 const jpeg=Uint8Array.of(255,216,255,192,0,8,8,0,1,0,1,1);
 assert.equal(imagePreviewMime(jpeg),'image/jpeg');jpeg[9]=32;assert.throws(()=>imagePreviewMime(jpeg),/dimensions/);
});
