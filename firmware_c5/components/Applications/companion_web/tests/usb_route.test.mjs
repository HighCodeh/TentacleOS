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
import {parseUsbRoute,setUsbRoute} from '../src/usb_route.mjs';
const state=(native,pending,error=0)=>{const bytes=Uint8Array.of(1,+native,1,+pending,0,0,0,0);new DataView(bytes.buffer).setInt32(4,error,true);return bytes;};
test('route status validates version, size and booleans',()=>{
 assert.deepEqual(parseUsbRoute(state(true,false)),{native:true,owned:true,pending:false,error:0});
 assert.throws(()=>parseUsbRoute(new Uint8Array(8)));const bad=state(true,false);bad[2]=2;assert.throws(()=>parseUsbRoute(bad));
});
test('route changes wait for confirmed hardware state',async()=>{
 const calls=[];let polls=0;const link={command:async(cat,op,payload)=>{calls.push([cat,op]);if(op===0x87){assert.deepEqual([...payload],[1]);return new Uint8Array();}return state(++polls>1,polls<2);}};
 assert.equal((await setUsbRoute(link,true,{wait:async()=>{}})).native,true);assert.deepEqual(calls,[[0,0x87],[0,0x88],[0,0x88]]);
});
test('driver failure and mismatching route do not claim success',async()=>{
 for(const reply of [state(false,false,9),state(false,false)])await assert.rejects(setUsbRoute({command:async(c,op)=>op===0x87?new Uint8Array():reply},true));
});
test('timeout does not reissue the route mutation',async()=>{
 let writes=0;await assert.rejects(setUsbRoute({command:async(c,op)=>{if(op===0x87){writes++;return new Uint8Array();}return state(false,true);} },true,{wait:async()=>{}}),/pending/);assert.equal(writes,1);
});
