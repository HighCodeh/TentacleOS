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
import {GattSession,gattTarget,parseGattStatus,parseGattRecord} from '../src/gatt.mjs';
function characteristic() {
 const bytes=new Uint8Array(25);bytes.set([2,16,2,1,0,10,0,4,0,0x19,0x2a]);return bytes;
}
test('GATT parses bounded values, ATT errors and little-endian UUIDs',()=>{
 const data=new Uint8Array(72);data.set([3,48,1,5,0,4,0,2,0xaa,0xbb]);
 const parsed=parseGattStatus(data);assert.equal(parsed.error,5);assert.equal(parsed.truncated,true);
 assert.deepEqual([...parsed.value],[0xaa,0xbb]);data[8]=0;assert.equal(parsed.value[0],0xaa);
 const record=parseGattRecord(characteristic());assert.equal(record.uuid,'0x2a19');assert.equal(record.readable,true);
 const uuid=characteristic();uuid[1]=128;uuid.set(Array.from({length:16},(_,i)=>i),9);
 assert.equal(parseGattRecord(uuid).uuid,'0f0e0d0c-0b0a-0908-0706-050403020100');
});
test('GATT rejects malformed responses and inaccessible handles',()=>{
 for(const length of [0,71,73])assert.throws(()=>parseGattStatus(new Uint8Array(length)));
 for(const [offset,value] of [[0,7],[1,49],[2,2],[7,65]]){const bytes=new Uint8Array(72);bytes[offset]=value;assert.throws(()=>parseGattStatus(bytes));}
 for(const [offset,value] of [[0,0],[1,8],[3,0],[7,11]]){const bytes=characteristic();bytes[offset]=value;assert.throws(()=>parseGattRecord(bytes));}
 assert.throws(()=>parseGattRecord(new Uint8Array(24)));
 const scan=new Uint8Array(172);scan.set([1,2,3,4,5,6,1],160);assert.deepEqual([...gattTarget(scan)],[1,2,3,4,5,6,1]);
 scan[166]=4;assert.throws(()=>gattTarget(scan));
});
test('GATT closes after a pending start, without overlapping commands',async()=>{
 let release;const calls=[];
 const session=new GattSession({command:async(cat,op)=>{calls.push(op);if(op===0x66)await new Promise(resolve=>release=resolve);}},new Uint8Array(7));
 const start=session.start();await Promise.resolve();const close=session.close();assert.deepEqual(calls,[0x66]);release();await start;await close;
 assert.deepEqual(calls,[0x66,0x79]);await session.close();assert.equal(calls.length,2);await assert.rejects(session.status());
});
test('GATT stop retries a failed transport and cleans up an ambiguous start',async()=>{
 const calls=[];let stopFails=true;
 const session=new GattSession({command:async(cat,op)=>{calls.push(op);if(op===0x66)throw new Error('Lost ACK');if(stopFails){stopFails=false;throw new Error('Disconnected');}}},new Uint8Array(7));
 await assert.rejects(session.start());await assert.rejects(session.close());await session.close();assert.deepEqual(calls,[0x66,0x79,0x79]);
});
test('GATT reads only discovered readable handles and preserves native opcodes',async()=>{
 const calls=[];const session=new GattSession({command:async(cat,op,data)=>{assert.equal(cat,2);calls.push([op,data]);return op===0x77?characteristic():new Uint8Array(72);}},new Uint8Array(7));
 await session.start();await assert.rejects(session.read(4));await session.record(0);await session.read(4);
 assert.deepEqual([...calls.at(-1)[1]],[4,0]);assert.equal(calls.at(-1)[0],0x78);await session.status();await session.close();
});
