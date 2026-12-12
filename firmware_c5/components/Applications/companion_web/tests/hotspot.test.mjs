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
import {encodeHotspotPreset,parseHotspotPreset,saveHotspotPreset} from '../src/hotspot.mjs';
const config={ssid:'Highboy',passwordMode:0,maxClients:4,ip:'192.168.4.1'};
test('Hotspot preserves credentials explicitly and validates byte lengths',()=>{
 assert.deepEqual(Array.from(encodeHotspotPreset(config).slice(0,5)),[0,4,7,0,11]);
 for(const update of [{ssid:'é'.repeat(17)},{password:'secret'},{passwordMode:1,password:'short'},{maxClients:9},{ip:'1.2.3.999'},{ssid:'A\0B'}])assert.throws(()=>encodeHotspotPreset({...config,...update}));
 const data=new Uint8Array(53);data.set([1,7,4,1,1]);data.set(new TextEncoder().encode('192.168.4.1'),5);data.set(new TextEncoder().encode('Highboy'),21);assert.deepEqual(parseHotspotPreset(data),{ssid:'Highboy',maxClients:4,hasPassword:true,enabled:true,ip:'192.168.4.1'});data[1]=33;assert.throws(()=>parseHotspotPreset(data));
});
test('Hotspot save waits for persistence and never retries the mutation',async()=>{
 const calls=[];let polls=0;const link={command:async(_,op)=>{calls.push(op);return op===0x78?Uint8Array.of(1,0,0,0):Uint8Array.of(Number(++polls===1),0,0,0,0,0);}};
 assert.equal(await saveHotspotPreset(link,config,{wait:async()=>{}}),true);assert.deepEqual(calls,[0x78,0x79,0x79]);
 link.command=async(_,op)=>op===0x78?Uint8Array.of(1,0,0,0):Uint8Array.of(0,0,255,255,255,255);await assert.rejects(saveHotspotPreset(link,config),/failed/);
});
test('Hotspot cancellation stops polling but does not pretend to cancel accepted writes',async()=>{
 const calls=[],link={command:async(_,op)=>{calls.push(op);return Uint8Array.of(1,0,0,0);}};assert.equal(await saveHotspotPreset(link,config,{isCancelled:()=>true}),false);assert.deepEqual(calls,[0x78]);
});
