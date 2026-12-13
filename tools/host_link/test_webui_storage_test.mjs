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
import {storageTestSuite} from './webui_storage_test.mjs';
function status({pending=false,cancelled=false,error=0,percent=100}={}){
 const bytes=new Uint8Array(15),view=new DataView(bytes.buffer);
 bytes[0]=+pending;bytes[1]=percent;bytes[2]=+cancelled;view.setInt32(3,error,true);
 view.setFloat32(7,6,true);view.setFloat32(11,5,true);return bytes;
}
function fixture(){
 const calls=[],reports=[];let time=0,round=0;
 const link={connected:true,close:async()=>{link.connected=false;},command:async(category,op)=>{
  calls.push(op);assert.equal(category,0);
  if(op===0x40)return new Uint8Array(3);
  if(op===0x75){round++;return Uint8Array.of(round,0,0,0);}
  if(op===0x76)return status();
  if(op===0x77)return status({cancelled:true,error:0x103,percent:20});
  if(op===0x46)return Uint8Array.of(80,0,1,1,65,1,66);
  throw Error('Unexpected command');
 }};
 return {link,calls,reports,options:{now:()=>time,wait:async ms=>{time+=ms;},report:value=>reports.push(value)}};
}
test('completion, observed cancellation and reentry require subsequent firmware status',async()=>{
 const f=fixture();await storageTestSuite(f.link,f.options);
 assert.deepEqual(f.reports.map(x=>x.cancel),[false,true,false]);
 assert.equal(f.calls.filter(x=>x===0x46).length,3);assert(f.link.connected);
 assert.equal(f.calls.filter(x=>x===0x40).length,6);
 assert(f.reports.every(x=>x.scratchAbsent));
});
function directoryPage(name,more=false){
 const text=new TextEncoder().encode(name),data=new Uint8Array(9+text.length);
 data[0]=+more;data[1]=1;data[8]=text.length;data.set(text,9);return data;
}
test('preexisting benchmark file blocks starting and is never deleted',async()=>{
 const f=fixture(),command=f.link.command;
 f.link.command=async(cat,op)=>op===0x40?directoryPage('.hb_bench.tmp'):command(cat,op);
 await assert.rejects(storageTestSuite(f.link,f.options),/temporary file remains/);
 assert.equal(f.calls.length,0);assert.equal(f.reports.length,0);
});
test('leftover benchmark file on a later directory page fails cleanup evidence',async()=>{
 const f=fixture(),command=f.link.command;let listings=0;
 f.link.command=async(cat,op,payload)=>{
  if(op!==0x40)return command(cat,op,payload);
  listings++;
  if(listings===1)return new Uint8Array(3);
  if(listings===2)return directoryPage('config',true);
  assert.equal(new DataView(payload.buffer,payload.byteOffset).getUint32(1,true),1);
  return directoryPage('.hb_bench.tmp');
 };
 await assert.rejects(storageTestSuite(f.link,f.options),/temporary file remains/);
 assert.equal(f.reports.length,0);assert.equal(f.calls.filter(x=>x===0x75).length,1);
});
test('directory read failure cannot be reported as successful cleanup',async()=>{
 const f=fixture(),command=f.link.command;let listings=0;
 f.link.command=async(cat,op,payload)=>{
  if(op===0x40&&++listings===2)throw Error('Directory I/O failure');
  return command(cat,op,payload);
 };
 await assert.rejects(storageTestSuite(f.link,f.options),/Directory I\/O failure/);
 assert.equal(f.reports.length,0);
});
test('a cancellation that arrived too late does not count as cancellation coverage',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op)=>op===0x77?status():command(cat,op);
 await assert.rejects(storageTestSuite(f.link,f.options),/Cancellation was not observed/);
 assert.equal(f.reports.length,1);assert.equal(f.calls.filter(x=>x===0x75).length,2);
});
test('malformed result stops the worker before failing',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op)=>op===0x76?new Uint8Array():command(cat,op);
 await assert.rejects(storageTestSuite(f.link,f.options),/Invalid SD test/);
 assert.equal(f.calls.at(-1),0x77);assert.equal(f.reports.length,0);
});
test('persistent pending status and cleanup are bounded, then close the session',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op)=>[0x76,0x77].includes(op)?status({pending:true}):command(cat,op);
 await assert.rejects(storageTestSuite(f.link,f.options),/cleanup deadline/);
 assert(!f.link.connected);assert.equal(f.reports.length,0);
});
test('connection loss does not issue cleanup on a retired session',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op)=>{
  if(op===0x76){f.link.connected=false;throw Error('Session lost');}return command(cat,op);
 };
 await assert.rejects(storageTestSuite(f.link,f.options),/Session lost/);
 assert(!f.calls.includes(0x77));assert.equal(f.reports.length,0);
});
