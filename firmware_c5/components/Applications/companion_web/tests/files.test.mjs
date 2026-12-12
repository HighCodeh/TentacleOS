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
import {parseList, downloadFile, uploadFile, listPage} from '../src/files.mjs';
test('rejects malformed file lists and unsafe names',()=>{
  assert.deepEqual(parseList(Uint8Array.of(0,0)),[]);
  assert.throws(()=>parseList(Uint8Array.of(1,0)));
  assert.throws(()=>parseList(Uint8Array.of(1,0,0,0,0,0,0,2,46,46)));
});
test('pagination carries offset and path in separate fields',async()=>{
  await listPage({command:async(cat,op,data)=>{assert.equal(op,0x40);assert.equal(new DataView(data.buffer).getUint32(1,true),123);assert.equal(new TextDecoder().decode(data.slice(5)),'/sdcard');return Uint8Array.of(0,0);}},'/sdcard',123);
});
test('uploads chunks with acknowledged sizes and truncates only first write',async()=>{
  const bytes=new Uint8Array(7000).fill(37), sizes=[];
  await uploadFile({command:async(cat,op,data)=>{
    assert.equal(op,0x43);const view=new DataView(data.buffer);const offset=view.getUint32(0,true),pathlen=view.getUint16(5,true);
    assert.equal(data[4],offset===0?1:0);const payload=data.slice(7+pathlen);assert.ok(payload.length<=3072);assert.ok(payload.every(byte=>byte===37));sizes.push(payload.length);
    const result=new Uint8Array(4);new DataView(result.buffer).setUint32(0,payload.length,true);return result;
  }},'/sdcard/test.bin',new Blob([bytes]),()=>{},()=>false);
  assert.deepEqual(sizes,[3072,3072,856]);
});
test('download rejects early EOF and cancellation without unbounded reads',async()=>{
  await assert.rejects(()=>downloadFile({command:async()=>new Uint8Array()},'/sdcard/a',100,()=>{},()=>false),/completely/);
  await assert.rejects(()=>downloadFile({},'/sdcard/a',100,()=>{},()=>true),/cancelled/);
  await assert.rejects(()=>downloadFile({},'/sdcard/a',100*1024*1024,()=>{},()=>false),/64 MiB/);
});

test('rejects paths adjacent to the microSD root', async()=>{
  await assert.rejects(()=>listPage({},'/sdcardevil'),/valid device/);
  await assert.rejects(()=>listPage({},'/sdcard/../assets'),/valid device/);
});

test('flash assets can be listed and read but never uploaded through browser helpers',async()=>{
 const calls=[];const link={command:async(cat,op,payload)=>{calls.push(op);if(op===0x40){assert.equal(new TextDecoder().decode(payload.slice(5)),'/assets/ir');return Uint8Array.of(0,0);}assert.equal(op,0x42);return Uint8Array.of(1,2);}};
 await listPage(link,'/assets/ir');
 assert.equal((await downloadFile(link,'/assets/ir/tv.ir',2,()=>{},()=>false)).size,2);
 await assert.rejects(()=>uploadFile(link,'/assets/ir/tv.ir',new Blob(['x']),()=>{},()=>false),/read-only/);
 for(const path of ['/assetsevil/ir','/assets/../sdcard','/assets/ir/\0bad'])await assert.rejects(()=>listPage(link,path),/valid device/);
 assert.deepEqual(calls,[0x40,0x42]);
});


test('cancel during local upload read prevents a write; short source read cannot loop',async()=>{
 let cancelled=false,calls=0;
 const link={command:async()=>{calls++;throw Error('unexpected write');}};
 const file={size:10,slice(){return {arrayBuffer:async()=>{cancelled=true;return new ArrayBuffer(10);}};}};
 await assert.rejects(uploadFile(link,'/sdcard/a',file,()=>{},()=>cancelled),/cancelled/);
 assert.equal(calls,0);
 file.slice=()=>({arrayBuffer:async()=>new ArrayBuffer(0)});
 await assert.rejects(uploadFile(link,'/sdcard/a',file,()=>{},()=>false),/source file/);
 assert.equal(calls,0);
});
test('cancel during final network reply never reports a completed transfer',async()=>{
 let cancelled=false,progress=0;
 const link={command:async(_,op)=>{cancelled=true;return op===0x42?Uint8Array.of(42):Uint8Array.of(1,0,0,0);}};
 await assert.rejects(downloadFile(link,'/sdcard/a',1,()=>progress++,()=>cancelled),/cancelled/);
 cancelled=false;
 await assert.rejects(uploadFile(link,'/sdcard/a',new Blob(['a']),()=>progress++,()=>cancelled),/cancelled/);
 assert.equal(progress,0);
});
test('empty files are supported but cancelled empty downloads are not successful',async()=>{
 let calls=0;
 await uploadFile({command:async(_,op,data)=>{calls++;assert.equal(op,0x43);assert.equal(data[4],1);return new Uint8Array(4);}},'/sdcard/empty',new Blob([]),()=>{},()=>false);
 assert.equal(calls,1);
 assert.equal((await downloadFile({},'/sdcard/empty',0,()=>{},()=>false)).size,0);
 await assert.rejects(downloadFile({},'/sdcard/empty',0,()=>{},()=>true),/cancelled/);
});
test('invalid offsets and source sizes are rejected before transport',async()=>{
 for(const value of [-1,0.5,NaN,Infinity,0x100000000]){
 await assert.rejects(listPage({},'/sdcard',value),/offset/);
 await assert.rejects(uploadFile({},'/sdcard/a',{size:value},()=>{},()=>false),/limit/);
 }
 assert.throws(()=>parseList(Uint8Array.of(1,0,2,0,0,0,0,1,65)),/file type/);
});

for(const direction of ['upload','download'])for(const stage of ['reply','progress'])test(`${direction} retires on disconnect during ${stage} even after reconnect`,async()=>{
 const link=new EventTarget();link.connected=true;let calls=0,progressCalls=0,removed=0;
 const remove=link.removeEventListener.bind(link);link.removeEventListener=(...args)=>{removed++;remove(...args);};
 const reconnect=()=>{link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;};
 link.command=async(_,op)=>{calls++;if(stage==='reply')reconnect();return op===0x42?new Uint8Array(3072):Uint8Array.of(0,12,0,0);};
 const progress=()=>{progressCalls++;if(stage==='progress')reconnect();};
 const request=direction==='upload'?uploadFile(link,'/sdcard/test',new Blob([new Uint8Array(6144)]),progress,()=>false):downloadFile(link,'/sdcard/test',6144,progress,()=>false);
 await assert.rejects(request,/connection ended/);
 assert.equal(calls,1);assert.equal(progressCalls,stage==='reply'?0:1);assert.equal(removed,1);
});
test('disconnect during local file read prevents even the first upload write',async()=>{
 const link=new EventTarget();link.connected=true;let calls=0;
 link.command=async()=>{calls++;};
 const file={size:1,slice:()=>({arrayBuffer:async()=>{link.dispatchEvent(new Event('disconnected'));return new ArrayBuffer(1);}})};
 await assert.rejects(uploadFile(link,'/sdcard/test',file,()=>{},()=>false),/connection ended/);
 assert.equal(calls,0);
});

test('file listing preserves exact Unicode names and rejects damaged UTF-8',()=>{
 const entry=bytes=>Uint8Array.from([1,0,0,0,0,0,0,bytes.length,...bytes]);
 for(const name of ['ação.sub','日本語.lua','\ufeffsignal.sub','replacement-\ufffd.txt']){
  const encoded=new TextEncoder().encode(name),rows=parseList(entry(encoded));
  assert.equal(rows[0].name,name);assert.deepEqual(new TextEncoder().encode(rows[0].name),encoded);
 }
 for(const bytes of [[0xff],[0xc3],[0xc0,0xaf],[0xed,0xa0,0x80],[0xe2,0x28,0xa1]]){
  assert.throws(()=>parseList(entry(bytes)),/UTF-8 filename/);
 }
});

test('page state distinguishes a final nonempty page from a continuation',async()=>{
 const {listPageInfo}=await import('../src/files.mjs');
 for(const more of [0,1]){
  const result=await listPageInfo({command:async(category,op,data)=>{
   assert.equal(category,0);assert.equal(op,0x40);assert.equal(data[0],1);
   assert.equal(new DataView(data.buffer).getUint32(1,true),7);
   assert.equal(new TextDecoder().decode(data.subarray(5)),'/sdcard/scripts');
   return Uint8Array.of(more,1,0,0,9,0,0,0,1,97);
  }},'/sdcard/scripts',7);
  assert.equal(result.hasMore,!!more);assert.deepEqual(result.entries,[{directory:false,size:9,name:'a'}]);
 }
 for(const response of [[],[2,0,0],[1,0,0],[0,1,0]])
  await assert.rejects(()=>listPageInfo({command:async()=>Uint8Array.from(response)},'/sdcard'));
 assert.deepEqual(await listPageInfo({command:async()=>Uint8Array.of(0,0,0)},'/sdcard'),{entries:[],hasMore:false});
 for(const offset of [-1,1.5,0x100000000])await assert.rejects(()=>listPageInfo({},'/sdcard',offset),/offset/);
});
