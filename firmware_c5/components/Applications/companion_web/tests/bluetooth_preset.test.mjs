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
import {parseBluetoothPreset,encodeBluetoothPreset,saveBluetoothPreset} from '../src/bluetooth_config.mjs';
const limits={nameLimit:31,peerLimit:4};
const config={name:'Highboy',maxPeers:2,advertising:false};
test('master preferences expose visibility and enabled independently',()=>{
 const data=new Uint8Array(38);data.set([1,7,2,0,1,31,4]);data.set(new TextEncoder().encode('Highboy'),7);
 assert.deepEqual(parseBluetoothPreset(data),{...config,...limits,enabled:true});
 data[3]=2;assert.throws(()=>parseBluetoothPreset(data));
});
test('save is length delimited and does not change radio enabled preference',()=>{
 assert.deepEqual([...encodeBluetoothPreset(config,limits)],[7,2,0,...new TextEncoder().encode('Highboy')]);
 assert.throws(()=>encodeBluetoothPreset({...config,advertising:1},limits));
 assert.throws(()=>encodeBluetoothPreset({...config,name:'x'.repeat(32)},limits));
});
test('save waits for persistence and sends no radio commands',async()=>{
 const calls=[];let poll=0;
 const link={command:async(category,op,payload)=>{calls.push([category,op]);if(op===0x7e)return Uint8Array.of(9,0,0,0);assert.deepEqual([...payload],[9,0,0,0]);return Uint8Array.of(poll++===0?1:0,0,0,0,0,0);}};
 assert.equal(await saveBluetoothPreset(link,config,limits,{wait:async()=>{}}),true);
 assert.deepEqual(calls,[[2,0x7e],[2,0x80],[2,0x80]]);
});
test('storage errors are not reported as saved',async()=>{
 const link={command:async(c,op)=>op===0x7e?Uint8Array.of(1,0,0,0):Uint8Array.of(0,0,1,1,0,0)};
 await assert.rejects(saveBluetoothPreset(link,config,limits),/save failed/);
});
test('cancelled view stops polling without reissuing the save',async()=>{
 let calls=0;const link={command:async()=>{calls++;return Uint8Array.of(1,0,0,0);}};
 assert.equal(await saveBluetoothPreset(link,config,limits,{isCancelled:()=>true}),false);assert.equal(calls,1);
});
