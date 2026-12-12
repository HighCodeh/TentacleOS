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
import {parseDiagnostics,parseBootMap,parseLastCrash} from '../src/diagnostics.mjs';

test('diagnostics preserves heap counters, flags and nonzero buffer offsets',()=>{
 const backing=new Uint8Array(64),data=backing.subarray(8,56),view=new DataView(data.buffer,data.byteOffset,data.length);data[0]=1;data[1]=5;
 for(let n=1;n<=11;n++)view.setUint32(n*4,n*123456,true);
 const result=parseDiagnostics(data);assert.equal(result.internalFree,246912);assert.equal(result.abnormalBoots,1358016);assert.equal(result.c5Alive,true);assert.equal(result.bootLoop,false);assert.equal(result.requiredOk,true);
 for(let size=0;size<48;size++)assert.throws(()=>parseDiagnostics(data.subarray(0,size)));
 data[1]=8;assert.throws(()=>parseDiagnostics(data));data[1]=5;data[0]=2;assert.throws(()=>parseDiagnostics(data));
});
test('boot map keeps signed errors and rejects truncated or trailing records',()=>{
 const data=Uint8Array.of(2,1,0,0,0,0,3,105,50,99,0,255,255,255,255,2,115,100);
 assert.deepEqual(parseBootMap(data),[{required:true,error:0,name:'i2c'},{required:false,error:-1,name:'sd'}]);
 for(let size=0;size<data.length;size++)assert.throws(()=>parseBootMap(data.subarray(0,size)));
 assert.throws(()=>parseBootMap(Uint8Array.of(...data,0)));assert.deepEqual(parseBootMap(Uint8Array.of(0)),[]);
 const invalid=data.slice();invalid[1]=2;assert.throws(()=>parseBootMap(invalid));
});
test('crash report preserves full-width addresses and checks text bounds',()=>{
 const data=new Uint8Array(31);data[0]=3;data[1]=4;data[22]=3;data[23]=4;data.set(new TextEncoder().encode('ui0WDT!'),24);new DataView(data.buffer).setUint32(2,0xFFFFFFFF,true);
 const result=parseLastCrash(data);assert.equal(result.pc,0xFFFFFFFF);assert.equal(result.task,'ui0');assert.equal(result.reason,'WDT!');assert.equal(result.hasDump,true);
 for(let size=0;size<data.length;size++)assert.throws(()=>parseLastCrash(data.subarray(0,size)));
 data[22]=17;assert.throws(()=>parseLastCrash(data));
});

test('extended diagnostics distinguishes die temperature from unavailable',()=>{
 const data=new Uint8Array(52),view=new DataView(data.buffer);data[0]=2;data[1]=8;view.setInt32(48,-4500,true);
 assert.equal(parseDiagnostics(data).dieTemperature,-4.5);
 data[1]=0;assert.equal(parseDiagnostics(data).dieTemperature,null);
 data[1]=8;view.setInt32(48,201000,true);assert.throws(()=>parseDiagnostics(data));
 data[1]=16;assert.throws(()=>parseDiagnostics(data));
});
