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
import {encodeSpiConfig,parseSpiBytes,parseSpiStatus,HeaderSpiSession} from '../src/header_spi.mjs';
const config={clock:1000000,cs:9,control:7,mode:0};
test('SPI validates configuration, hex input and status before access',()=>{
 assert.deepEqual(Array.from(encodeSpiConfig(config)),[64,66,15,0,9,7,0]);
 for(const change of [{clock:99999},{clock:4000001},{cs:13},{control:9},{mode:4}])assert.throws(()=>encodeSpiConfig({...config,...change}));
 assert.deepEqual(Array.from(parseSpiBytes('00 a5 FF')),[0,165,255]);for(const value of ['', '0','0xFF','FG','FF '.repeat(65)])assert.throws(()=>parseSpiBytes(value));
 const data=new Uint8Array(9);data.set([1,3,9,7,0]);new DataView(data.buffer).setUint32(5,1000000,true);assert.equal(parseSpiStatus(data).ready,true);data[1]=2;assert.throws(()=>parseSpiStatus(data));assert.throws(()=>parseSpiStatus(data.slice(1)));
});
test('SPI close drains pending open and retries only cleanup',async()=>{
 let resolve,fail=true;const calls=[],session=new HeaderSpiSession({command:async(_,op)=>{calls.push(op);if(op===0x6b)return new Promise(done=>resolve=done);if(fail)throw Error('transport');return Uint8Array.of(0);}});
 const opening=session.open(config);await Promise.resolve();const closing=session.close();resolve();await opening;await assert.rejects(closing,/transport/);assert.equal(session.opened,true);await assert.rejects(session.transfer(Uint8Array.of(0)));fail=false;await session.close();assert.deepEqual(calls,[0x6b,0x6e,0x6e]);assert.equal(session.opened,false);
});
test('SPI snapshots TX input and never repeats failed transactions',async()=>{
 const calls=[],session=new HeaderSpiSession({command:async(_,op,data)=>{calls.push([op,data]);return op===0x6c?Uint8Array.of(42):new Uint8Array();}});await session.open(config);const tx=Uint8Array.of(12);const response=session.transfer(tx);tx[0]=99;assert.deepEqual(Array.from(await response),[42]);assert.equal(calls[1][1][0],12);await assert.rejects(session.transfer(Uint8Array.of(1,2)),/Incomplete/);assert.equal(calls.filter(([op])=>op===0x6c).length,2);await assert.rejects(session.control(1));await assert.rejects(session.transfer(new Uint8Array(65)));
});
