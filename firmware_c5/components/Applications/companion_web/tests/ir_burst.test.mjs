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
import {loadBurst,sendBurst} from '../src/ir_burst.mjs';
function listing(rows){
 const bytes=new Uint8Array(2+rows.reduce((n,row)=>n+6+row.name.length,0)),view=new DataView(bytes.buffer);view.setUint16(0,rows.length,true);let offset=2;
 for(const row of rows){bytes[offset]=row.directory?1:0;bytes[offset+5]=row.name.length;bytes.set(new TextEncoder().encode(row.name),offset+6);offset+=6+row.name.length;}
 return bytes;
}
test('burst enumerates root files, filters directories and sorts case-insensitively',async()=>{
 const offsets=[];const result=await loadBurst({command:async(cat,op,payload)=>{
  assert.equal(cat,0);assert.equal(op,0x40);const skip=new DataView(payload.buffer).getUint32(1,true);offsets.push(skip);
  assert.equal(new TextDecoder().decode(payload.slice(5)),'/sdcard/ir');
  return skip?listing([]):listing([{name:'z.IR'},{name:'folder.ir',directory:true},{name:'a.ir'},{name:'.hidden.ir'},{name:'notes.txt'}]);
 }});
 assert.deepEqual(result,{files:[{name:'a.ir',path:'/sdcard/ir/a.ir'},{name:'z.IR',path:'/sdcard/ir/z.IR'}],limited:false,cancelled:false});assert.deepEqual(offsets,[0,5]);
});
test('burst bounds review to 64 files and supports cancellation during a pending list',async()=>{
 const result=await loadBurst({command:async()=>listing(Array.from({length:65},(_,i)=>({name:`${i}.ir`})))});
 assert.equal(result.files.length,64);assert.equal(result.limited,true);
 let cancelled=false,release;const pending=loadBurst({command:()=>new Promise(resolve=>{release=resolve;})},()=>cancelled);
 cancelled=true;release(listing([{name:'a.ir'}]));assert.equal((await pending).cancelled,true);
});
test('burst opens each file, sends only index zero and closes with serialized spacing',async()=>{
 const calls=[],waits=[],progress=[];
 const result=await sendBurst({command:async(...args)=>{calls.push(args);return args[1]===0x20?Uint8Array.of(4,0):new Uint8Array();}},[{name:'a.ir',path:'/sdcard/ir/a.ir'},{name:'b.ir',path:'/sdcard/ir/b.ir'}],{wait:async ms=>waits.push(ms),progress:(...args)=>progress.push(args)});
 assert.deepEqual(result,{sent:2,cancelled:false});assert.deepEqual(calls.map(args=>args[1]),[0x20,0x22,0x20,0x22,0x23]);assert.deepEqual([...calls[1][2]],[0,0]);assert.deepEqual(waits,[180]);assert.deepEqual(progress,[[1,2,'a.ir'],[2,2,'b.ir']]);
});
test('burst drains cancellation during open without sending and closes on errors without retry',async()=>{
 let cancelled=false,release;const calls=[];
 const pending=sendBurst({command:async(c,op)=>{calls.push(op);if(op===0x20)return new Promise(resolve=>{release=resolve;});}},[{name:'a.ir',path:'/sdcard/ir/a.ir'}],{cancelled:()=>cancelled});
 cancelled=true;release(Uint8Array.of(1,0));assert.deepEqual(await pending,{sent:0,cancelled:true});assert.deepEqual(calls,[0x20,0x23]);
 for(const failure of ['open','empty','send','close']){
  const ops=[];await assert.rejects(sendBurst({command:async(c,op)=>{ops.push(op);if((failure==='open'&&op===0x20)||(failure==='send'&&op===0x22)||(failure==='close'&&op===0x23))throw new Error('failed');return Uint8Array.of(failure==='empty'?0:1,0);}},[{name:'a.ir',path:'/sdcard/ir/a.ir'}]));
  assert.equal(ops.at(-1),0x23);assert.equal(ops.filter(op=>op===0x22).length,failure==='open'||failure==='empty'?0:1);
 }
});
