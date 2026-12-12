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
import {parseLEDColors,encodeLEDColors} from '../src/led_colors.mjs';
test('LED colors preserve native RGB order, black and full intensity',()=>{
 const colors=['#123456','#000000','#ffffff'],bytes=encodeLEDColors(colors);
 assert.deepEqual([...bytes],[0x56,0x34,0x12,0,0,0,0,0,255,255,255,0]);
 assert.deepEqual(parseLEDColors(bytes),colors);
 const padded=new Uint8Array(20);padded.set(bytes,4);assert.deepEqual(parseLEDColors(padded.subarray(4,16)),colors);
});
test('LED colors reject malformed lengths, RGB overflow and invalid picker values',()=>{
 for(const count of [0,11,13,16])assert.throws(()=>parseLEDColors(new Uint8Array(count)));
 for(const offset of [3,7,11]){const bytes=new Uint8Array(12);bytes[offset]=1;assert.throws(()=>parseLEDColors(bytes));}
 for(const colors of [[],['#ffffff'],['red','#000000','#ffffff'],['#ffffff00','#000000','#ffffff']])assert.throws(()=>encodeLEDColors(colors));
});
