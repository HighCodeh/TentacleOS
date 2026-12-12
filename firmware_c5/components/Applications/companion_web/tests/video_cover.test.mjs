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
import {parseCoverInfo,coverMime,loadVideoCover} from '../src/video_cover.mjs';
function descriptor(size=45,offset=1234,format=2){const b=new Uint8Array(9),v=new DataView(b.buffer);b[0]=format;v.setUint32(1,offset,true);v.setUint32(5,size,true);return b;}
function png(width=64,height=64){const b=new Uint8Array(45),v=new DataView(b.buffer);b.set([137,80,78,71,13,10,26,10]);v.setUint32(8,13);v.setUint32(12,0x49484452);v.setUint32(16,width);v.setUint32(20,height);v.setUint32(37,0x49454e44);return b;}
test('cover descriptor rejects large allocations and wrapped file ranges',()=>{
 assert.equal(parseCoverInfo(new Uint8Array(9)),null);
 for(const b of [new Uint8Array(8),descriptor(0),descriptor(5*1024*1024),descriptor(32,0xfffffff0),descriptor(1,1,3),descriptor(1,1,0)])assert.throws(()=>parseCoverInfo(b));
 assert.deepEqual(parseCoverInfo(descriptor()),{format:2,offset:1234,size:45});
});
test('cover image dimensions checked before allocating a browser decoder',()=>{
 assert.equal(coverMime(png(),2),'image/png');
 const jpeg=Uint8Array.of(255,216,255,224,0,2,255,192,0,8,8,0,64,0,80,1);
 assert.equal(coverMime(jpeg,1),'image/jpeg');
 for(const [data,type] of [[png(0),2],[png(5000),2],[png().subarray(0,32),2],[Uint8Array.of(255,216,255,224,255,255),1],[Uint8Array.of(255,216,255,218),1],[png(),1]])assert.throws(()=>coverMime(data,type));
});
test('cover reads only its range and never fetches the complete video',async()=>{
 const image=png(),commands=[];
 const link={command:async(cat,op,payload)=>{commands.push(op);if(op===0x16){assert.equal(cat,10);return descriptor();}assert.equal(cat,0);assert.equal(op,0x42);const view=new DataView(payload.buffer);assert.equal(view.getUint32(0,true),1234);assert.equal(view.getUint16(4,true),45);return image;}};
 const blob=await loadVideoCover(link,'/sdcard/movie.mp4');assert.equal(blob.type,'image/png');assert.equal(blob.size,45);assert.deepEqual(commands,[0x16,0x42]);
});
test('cancel after the cover descriptor prevents all image reads',async()=>{
 let cancelled=false;const link={command:async(cat,op)=>{assert.equal(op,0x16);cancelled=true;return descriptor();}};
 await assert.rejects(loadVideoCover(link,'/sdcard/movie.mp4',{isCancelled:()=>cancelled}),/cancelled/);
});
test('cancel during a chunk prevents the next chunk and suppresses progress',async()=>{
 let cancelled=false,calls=0;
 const link={command:async(cat,op)=>{calls++;if(op===0x16)return descriptor(7000);cancelled=true;return new Uint8Array(3072);}};
 await assert.rejects(loadVideoCover(link,'/sdcard/movie.mp4',{isCancelled:()=>cancelled,progress:()=>assert.fail('late progress')}),/cancelled/);assert.equal(calls,2);
});
test('missing cover is explicit and truncated image reads fail',async()=>{
 assert.equal(await loadVideoCover({command:async()=>new Uint8Array(9)},'/sdcard/movie.mp4'),null);
 const link={command:async(cat,op)=>op===0x16?descriptor():new Uint8Array()};
 await assert.rejects(loadVideoCover(link,'/sdcard/movie.mp4'),/read completely/);
});

test('video cover rejects animated PNG and truncated chunks before decoding',async()=>{
 const still=png();
 const animated=new Uint8Array(65);animated.set(still.subarray(0,33));
 const view=new DataView(animated.buffer);view.setUint32(33,8);view.setUint32(37,0x6163544c);view.setUint32(41,100000);animated.set(still.subarray(33),53);
 for(const [bytes,message] of [[animated,/Animated PNG/],[still.subarray(0,33),/Truncated PNG/]]){
  const link={command:async(cat,op)=>op===0x16?descriptor(bytes.length):bytes};
  await assert.rejects(loadVideoCover(link,'/sdcard/cover.mp4'),message);
 }
});
