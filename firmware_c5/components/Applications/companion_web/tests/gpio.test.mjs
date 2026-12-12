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
import {parseGpioInfo,GpioSession} from '../src/gpio.mjs';
test('GPIO parses bounded metadata with unknown readings',()=>{
 const data=new Uint8Array(98);data.set([1,13,12,0,1,255,255,255,255,0]);assert.equal(parseGpioInfo(data,13).input,null);assert.equal(parseGpioInfo(data,13).owned,false);
 for(let size=0;size<98;size++)assert.throws(()=>parseGpioInfo(data.slice(0,size),13));
 for(const [index,value] of [[0,2],[3,8],[4,2],[5,4],[6,2],[7,2],[8,101],[9,2]]){const bad=data.slice();bad[index]=value;assert.throws(()=>parseGpioInfo(bad,13));}
 assert.throws(()=>parseGpioInfo(data,12));data.fill(65,10,26);assert.throws(()=>parseGpioInfo(data,13));
});
test('GPIO close drains pending open and retains cleanup on transport failure',async()=>{
 let release,fail=true;const calls=[],session=new GpioSession({command:async(_,op)=>{calls.push(op);if(op===0x68)return new Promise(resolve=>release=resolve);if(fail)throw new Error('Timeout');return Uint8Array.of(0);}});
 await assert.rejects(session.set(13,0,1));const opening=session.open();await Promise.resolve();const closing=session.close();assert.deepEqual(calls,[0x68]);release();await opening;await assert.rejects(closing,/Timeout/);assert.equal(session.opened,true);fail=false;await session.close();assert.equal(session.opened,false);assert.deepEqual(calls,[0x68,0x6a,0x6a]);await assert.rejects(session.set(13,0,1));
});
test('GPIO rejects invalid operations locally and waits for cleanup acknowledgment',async()=>{
 let closes=0;const calls=[],session=new GpioSession({command:async(_,op,data)=>{calls.push([op,data]);return op===0x6a?Uint8Array.of(++closes<2?1:0):new Uint8Array();}});
 await session.open();for(const args of [[0,0,0],[19,0,0],[13,3,0],[13,0,4],[13,1,2],[13,2,101]])await assert.rejects(session.set(...args));assert.equal(calls.length,1);await session.set(13,2,50);assert.deepEqual(Array.from(calls[1][1]),[13,2,50]);await session.close({wait:async()=>{}});assert.equal(closes,2);
});

test('retired GPIO session never sends a cleanup retry into a new connection',async()=>{
 const calls=[],session=new GpioSession({command:async(_,op)=>{calls.push(op);return op===0x6a?Uint8Array.of(1):new Uint8Array();}});
 await session.open();await assert.rejects(session.close({wait:async()=>session.retire()}),/disconnected/);
 assert.deepEqual(calls,[0x68,0x6a]);assert.equal(session.opened,true);
 await assert.rejects(session.info(13),/disconnected/);assert.equal(calls.length,2);
});
