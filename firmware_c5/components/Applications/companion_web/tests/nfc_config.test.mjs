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
import {NfcConfigSession,parseNfcConfig} from '../src/nfc_config.mjs';
const status=(running=true)=>{const b=new Uint8Array(32);new DataView(b.buffer).setUint32(0,7,true);b[4]=1;b[5]=running?3:0;return b;};
test('configuration validates tickets and complete status frames',()=>{
 assert.equal(parseNfcConfig(status(),7).ready,true);
 assert.throws(()=>parseNfcConfig(status(),8));assert.throws(()=>parseNfcConfig(new Uint8Array(31),7));
 const b=status();b[28]=2;assert.throws(()=>parseNfcConfig(b,7));b[28]=0;b[31]=1;assert.throws(()=>parseNfcConfig(b,7));
});
test('close drains startup and confirms asynchronous release',async()=>{
 const calls=[];let finish,reads=0;
 const link={connected:true,command:async(c,op,payload)=>{assert.equal(c,0x12);calls.push(op);if(op===0x40)return new Promise(resolve=>finish=resolve);if(op===0x42){assert.deepEqual([...payload],[7,0,0,0]);return new Uint8Array();}return status(reads++===0);}};
 const session=new NfcConfigSession(link),start=session.start();await Promise.resolve();
 const close=session.close({wait:async()=>{}});finish(Uint8Array.of(7,0,0,0));await start;await close;
 assert.deepEqual(calls,[0x40,0x42,0x41,0x41]);assert.equal(session.attempted,false);
 await assert.rejects(session.submit(1));
});
test('unknown start acknowledgement retires Companion instead of guessing owner',async()=>{
 let closed=0;const link={connected:true,command:async()=>new Uint8Array(),close:async()=>closed++};
 const session=new NfcConfigSession(link);await assert.rejects(session.start());await session.close();assert.equal(closed,1);
});
test('invalid operations never reach firmware',async()=>{
 let calls=0;const link={connected:true,command:async()=>{calls++;return Uint8Array.of(7,0,0,0);}};
 const session=new NfcConfigSession(link);await session.start();await assert.rejects(session.submit(7));await assert.rejects(session.submit(-1));assert.equal(calls,1);
});
