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
import {LoRaLabSession,parseLabStatus} from '../src/lora_lab.mjs';
test('lab parser distinguishes missing RSSI and preserves signed packet metadata',()=>{
 const data=new Uint8Array(53),view=new DataView(data.buffer);data[0]=1;assert.equal(parseLabStatus(data).rssi,null);data[12]=1;view.setInt16(20,-101,true);data[35]=20;data[38]=253;data[39]=0xab;view.setUint16(51,0x1234,true);const result=parseLabStatus(data);assert.equal(result.rssi,-101);assert.equal(result.snr,-3);assert.equal(result.prefix.length,12);assert.equal(result.deviceErrors,0x1234);
 for(let length=0;length<53;length++)assert.throws(()=>parseLabStatus(data.subarray(0,length)));
 for(const [offset,value] of [[0,2],[1,4],[2,2],[3,2],[33,2],[34,2]]){const bad=data.slice();bad[offset]=value;assert.throws(()=>parseLabStatus(bad));}
});
test('lab cleanup follows lost start acknowledgment and waits for backend retirement',async()=>{
 const calls=[];let stops=0;const session=new LoRaLabSession({command:async(_,op)=>{calls.push(op);if(op===0x19)throw Error('ack lost');return Uint8Array.of(++stops<3?1:0);}});
 await assert.rejects(session.start(1));assert.equal(calls.length,0);await assert.rejects(session.start(433920000),/ack lost/);assert.ok(session.opened);
 await session.close({wait:async()=>{}});assert.deepEqual(calls,[0x19,0x1A,0x1A,0x1A]);assert.ok(!session.opened);await assert.rejects(session.reset());
});
