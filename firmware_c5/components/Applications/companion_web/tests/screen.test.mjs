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
import {ScreenFrames} from '../src/screen.mjs';
function strip(width,y,rows,color){const bytes=new Uint8Array(6+width*rows*2),v=new DataView(bytes.buffer);v.setUint16(0,y,true);v.setUint16(2,rows,true);v.setUint16(4,width,true);for(let i=6;i<bytes.length;i+=2)v.setUint16(i,color,true);return bytes;}
test('assembles RGB565 little-endian frames in both orientations',()=>{
 for(const width of [240,320]){const height=width===240?320:240,decoder=new ScreenFrames();let image;
 for(let y=0;y<height;y+=8)image=decoder.accept(strip(width,y,8,0xf800));
 assert.equal(image.width,width);assert.equal(image.height,height);assert.deepEqual(Array.from(image.pixels.slice(0,4)),[255,0,0,255]);}
});
test('discards missing strips and bounds geometry',()=>{
 const decoder=new ScreenFrames();assert.equal(decoder.accept(strip(240,0,8,0)),null);assert.equal(decoder.accept(strip(240,16,8,0)),null);
 assert.throws(()=>decoder.accept(strip(1000,0,1,0)),/geometry/);assert.throws(()=>decoder.accept(new Uint8Array(2)),/Incomplete/);
});
