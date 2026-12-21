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
import {parseWiFiRegion,readWiFiRegions,readWiFiRegion,applyWiFiRegion} from '../src/wifi_region.mjs';
const state=(code='BR',policy=1)=>Uint8Array.of(1,...new TextEncoder().encode(code),policy,1,13,0xfe,0xff,0xef,3);
const page=(entries,total=entries.length)=>Uint8Array.of(1,total,entries.length,...entries.flatMap(([code,name])=>[...new TextEncoder().encode(code),name.length,...new TextEncoder().encode(name)]));
test('region decoder accepts sliced buffers and maps channel bits',()=>{
 const bytes=new Uint8Array(20);bytes.set(state(),3);const value=parseWiFiRegion(bytes.subarray(3,13));
 assert.equal(value.code,'BR');assert.equal(value.lastChannel,13);assert.equal(value.automatic,false);assert.ok(value.channels5G.includes(161));assert.ok(!value.channels5G.includes(144));
 for(let n=0;n<12;n++)if(n!==10)assert.throws(()=>parseWiFiRegion(new Uint8Array(n)));
 for(const [offset,value] of [[0,2],[1,0],[2,0xff],[3,2],[4,0],[5,0],[5,15],[6,0xff],[9,0xff]]){
  const bytes=state();bytes[offset]=value;assert.throws(()=>parseWiFiRegion(bytes));
 }
 assert.equal(parseWiFiRegion(state('01',0)).automatic,true);
});
test('catalog paginates, validates and stops at cancellation',async()=>{
 const calls=[];const entries=[['BR','Brazil'],['US','United States']];
 const link={command:async(cat,op,data)=>{assert.equal(cat,1);assert.equal(op,0x6a);calls.push(data[0]);return page([entries[data[0]]],2);}};
 assert.deepEqual(await readWiFiRegions(link),entries.map(([code,name])=>({code,name})));assert.deepEqual(calls,[0,1]);
 let cancelled=false;calls.length=0;link.command=async()=>{calls.push(0);cancelled=true;return page([entries[0]],2);};
 assert.equal(await readWiFiRegions(link,{isCancelled:()=>cancelled}),null);assert.equal(calls.length,1);
 const malformed=[Uint8Array.of(),Uint8Array.of(1,0,0),Uint8Array.of(1,65,1),Uint8Array.of(1,1,0),Uint8Array.of(2,1,1),page([['br','Brazil']]),page([['BR','']]),page([['BR','x'.repeat(25)]]),page([['BR','bad\n']]),page([['BR','Brazil'],['BR','Brazil']])];
 const good=page([entries[0]]);malformed.push(good.slice(0,-1),Uint8Array.of(...good,0));
 for(const data of malformed)await assert.rejects(readWiFiRegions({command:async()=>data}));
 let count=0;await assert.rejects(readWiFiRegions({command:async()=>++count===1?page([entries[0]],2):page([entries[1]],3)}));
});
test('GET and SET validate readback and never replay an uncertain mutation',async()=>{
 let calls=0;const link={command:async(cat,op,data)=>{++calls;assert.equal(cat,1);if(op===0x69)assert.deepEqual(data,new TextEncoder().encode('BR'));return state();}};
 assert.equal((await readWiFiRegion(link)).code,'BR');assert.equal((await applyWiFiRegion(link,'BR')).code,'BR');assert.equal(calls,2);
 await assert.rejects(applyWiFiRegion(link,'br'));assert.equal(calls,2);
 for(const reply of [state('US'),state('BR',0),new Uint8Array()])await assert.rejects(applyWiFiRegion({command:async()=>reply},'BR'));
 calls=0;await assert.rejects(applyWiFiRegion({command:async()=>{++calls;throw new Error('timeout');}},'BR'));assert.equal(calls,1);
});
