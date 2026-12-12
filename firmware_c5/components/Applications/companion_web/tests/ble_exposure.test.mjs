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
import {isExposureAdvertisement,BleExposureSession} from '../src/ble_exposure.mjs';
const frame=(id=1,payload=[3,0x16,0x6f,0xfd])=>{const bytes=new Uint8Array(40);bytes[0]=id;bytes[7]=200;bytes[8]=payload.length;bytes.set(payload,9);return bytes;};
test('GAEN detector recognizes only bounded service fields, not arbitrary payload bytes',()=>{
 for(const bytes of [[3,0x16,0x6f,0xfd],[5,2,0,0,0x6f,0xfd],[3,3,0x6f,0xfd],[2,1,6,3,0x16,0x6f,0xfd]])assert.equal(isExposureAdvertisement(Uint8Array.from(bytes)),true);
 for(const bytes of [[],[3,0xff,0x6f,0xfd],[3,0x16,0xfd,0x6f],[4,0x16,0x6f,0xfd],[0,3,0x16,0x6f,0xfd],[2,2,0x6f],[3,0x16,0,0]])assert.equal(isExposureAdvertisement(Uint8Array.from(bytes)),false);
 assert.equal(isExposureAdvertisement(null),false);
});
test('exposure list deduplicates addresses, refreshes RSSI and expires after sixty seconds',async()=>{
 let now=0;const session=new BleExposureSession({connected:true,command:async()=>Uint8Array.of(1,0,0,0)},()=>now);
 await session.start();session.accept(frame());session.accept(frame(2,[3,0x16,0,0]));assert.equal(session.rows.length,1);assert.equal(session.received,2);assert.equal(session.matches,1);
 now=30000;const next=frame();next[7]=180;session.accept(next);assert.equal(session.rows.length,1);assert.equal(session.rows[0].rssi,-76);
 now=90000;session.refresh();assert.equal(session.rows.length,1);now++;session.refresh();assert.equal(session.rows.length,0);
});
test('exposure capacity remains bounded and expired slots become available',async()=>{
 let now=0;const session=new BleExposureSession({connected:true,command:async()=>Uint8Array.of(1,0,0,0)},()=>now);await session.start();
 for(let i=0;i<101;i++)session.accept(frame(i));assert.equal(session.rows.length,100);assert.equal(session.overflow,1);assert.equal(session.matches,101);
 session.accept(new Uint8Array(1));assert.equal(session.invalid,1);
 now=60001;session.accept(frame(101));assert.equal(session.rows.length,1);session.closing=true;session.accept(frame(102));assert.equal(session.rows.length,1);
});
