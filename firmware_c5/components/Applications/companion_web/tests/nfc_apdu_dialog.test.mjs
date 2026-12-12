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
import {showNfcApdu} from '../src/nfc_apdu_dialog.mjs';
class Element{
 constructor(){this.nodes=new Map();this.children=[];this.listeners={};this.classList={toggle(){}};}
 querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
 append(...values){this.children.push(...values);}
 replaceChildren(...values){this.children=values;}
 addEventListener(key,fn){this.listeners[key]=fn;}
 showModal(){}
 close(){this.listeners.close?.();}
 remove(){this.removed=true;}
}
test('APDU start feedback clears after acknowledgement and leaves terminal error visible',async()=>{
 const previous=globalThis.document,body=new Element();globalThis.document={body,createElement:()=>new Element()};
 const link=new EventTarget();link.connected=true;let acknowledge,statusRead;
 const observed=new Promise(resolve=>statusRead=resolve);
 link.command=async(category,op)=>{
  assert.equal(category,0x12);
  if(op===0x30)return new Promise(resolve=>acknowledge=resolve);
  assert.ok([0x31,0x32].includes(op));const bytes=new Uint8Array(68);bytes[0]=1;bytes[5]=6;new DataView(bytes.buffer).setInt32(8,0x107,true);if(op===0x31)statusRead();return bytes;
 };
 try{
  const done=showNfcApdu(link),dialog=body.children[0],q=key=>dialog.querySelector(key);
  const starting=q('[data-start]').onclick();await new Promise(resolve=>setImmediate(resolve));
  assert.equal(q('[data-message]').textContent,'Starting card session…');
  acknowledge(Uint8Array.of(1,0,0,0));await starting;assert.equal(q('[data-message]').textContent,'');
  await observed;await new Promise(resolve=>setImmediate(resolve));
  assert.match(q('[data-state]').textContent,/Error.*0x107/);assert.equal(q('[data-message]').textContent,'');
  await q('[data-close]').onclick();await done;assert.ok(dialog.removed);
 }finally{globalThis.document=previous;}
});
