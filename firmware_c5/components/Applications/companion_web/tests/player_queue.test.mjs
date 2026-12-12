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
import {adjacentTrack,switchTrack,scanMusicLibrary} from '../src/player_queue.mjs';
const entry=name=>({name,directory:false,size:12});
const pages=[[entry('a.mp3'),{name:'folder',directory:true},entry('note.txt')],[entry('b.WAV'),entry('c.mp3')],[]];
const list=async(_,folder,offset)=>{assert.equal(folder,'/sdcard/music');return offset===0?pages[0]:offset===3?pages[1]:pages[2];};
test('folder queue crosses pages, skips nonmusic and wraps both ends',async()=>{
 for(const [name,direction,expected] of [['a.mp3',1,'b.WAV'],['a.mp3',-1,'c.mp3'],['b.WAV',-1,'a.mp3'],['c.mp3',1,'a.mp3']])assert.equal((await adjacentTrack({},'/sdcard/music/'+name,direction,{list})).name,expected);
 await assert.rejects(adjacentTrack({},'/sdcard/music/missing.mp3',1,{list}),/no longer/);
});
test('late directory response cannot select a track after navigation',async()=>{
 let current=true;assert.equal(await adjacentTrack({},'/sdcard/music/a.mp3',1,{isCurrent:()=>current,list:async()=>{current=false;return pages[0];}}),null);
});
test('queue traversal is bounded even if a directory keeps growing',async()=>{
 let calls=0;await assert.rejects(adjacentTrack({},'/sdcard/a.mp3',1,{list:async()=>{calls++;return Array(1024).fill(entry('x.txt'));}}),/too large/);assert.equal(calls,9);
});
test('track switch waits for hardware cleanup before start',async()=>{
 const calls=[];let polls=0;
 const link={command:async(_,op,payload)=>{calls.push(op);if(op===0x13){const status=new Uint8Array(18);status[0]=polls++===0?1:0;return status;}if(op===0x10)assert.equal(new TextDecoder().decode(payload),'/sdcard/a.wav');return new Uint8Array();}};
 assert.equal(await switchTrack(link,{path:'/sdcard/a.wav'},{wait:async()=>{}}),true);
 assert.deepEqual(calls,[0x11,0x13,0x13,0x10]);
});
for(const reason of ['malformed','timeout','disconnect'])test('no next playback after '+reason,async()=>{
 let current=true,time=0,starts=0;
 const link={command:async(_,op)=>{if(op===0x10)starts++;if(op===0x13){if(reason==='malformed')return new Uint8Array(1);const status=new Uint8Array(18);status[0]=1;if(reason==='disconnect')current=false;return status;}return new Uint8Array();}};
 const task=switchTrack(link,{path:'/sdcard/a.wav'},{isCurrent:()=>current,now:()=>time,wait:async()=>time+=5000});
 if(reason==='disconnect')assert.equal(await task,false);else await assert.rejects(task);
 assert.equal(starts,0);
});

test('library matches depth-first SD/assets order and bounds depth and names',async()=>{
 const directories={
  '/sdcard':[entry('root.mp3'),{name:'music',directory:true},entry('.hidden.wav')],
  '/sdcard/music':[entry('one.WAV'),{name:'nested',directory:true}],
  '/sdcard/music/nested':[{name:'third',directory:true}],
  '/sdcard/music/nested/third':[entry('ok.mp3'),{name:'fourth',directory:true}],
  '/assets':[entry('builtin.wav'),entry('x'.repeat(190)+'.mp3')]
 };
 const visited=[];
 const result=await scanMusicLibrary({}, {list:async(_,folder,offset)=>{visited.push(folder);assert.ok(directories[folder]);return offset?[]:directories[folder];}});
 assert.deepEqual(result.tracks.map(file=>file.name),['root.mp3','one.WAV','ok.mp3','builtin.wav']);
 assert.equal(result.errors.length,0);assert.ok(!visited.some(folder=>folder.endsWith('fourth')));
});
test('library caps track retention and reports failed folders',async()=>{
 const result=await scanMusicLibrary({}, {list:async(_,folder,offset)=>{if(folder==='/sdcard')throw Error('Card unavailable');return offset?[]:Array.from({length:100},(_,i)=>entry(i+'.mp3'));}});
 assert.equal(result.tracks.length,64);assert.equal(result.truncated,true);assert.equal(result.errors[0].path,'/sdcard');
});
test('library cancellation ignores a late page and does not scan assets',async()=>{
 let current=true,calls=0;const result=await scanMusicLibrary({}, {isCurrent:()=>current,list:async()=>{calls++;current=false;return [entry('a.mp3')];}});
 assert.equal(calls,1);assert.equal(result.cancelled,true);assert.deepEqual(result.tracks,[]);
});
test('built-in audio uses the same checked stop/start path',async()=>{
 const calls=[];const link={command:async(_,op,payload)=>{calls.push(op);if(op===0x13)return new Uint8Array(18);if(op===0x10)assert.equal(new TextDecoder().decode(payload),'/assets/start.wav');return new Uint8Array();}};
 assert.equal(await switchTrack(link,{path:'/assets/start.wav'}),true);assert.deepEqual(calls,[0x11,0x13,0x10]);
});
test('cancel while Start is in flight stops the acknowledged track',async()=>{
 let current=true;const calls=[];const link={connected:true,command:async(_,op)=>{calls.push(op);if(op===0x13)return new Uint8Array(18);if(op===0x10)current=false;return new Uint8Array();}};
 assert.equal(await switchTrack(link,{path:'/sdcard/a.wav'},{isCurrent:()=>current}),false);
 assert.deepEqual(calls,[0x11,0x13,0x10,0x11]);
});

test('retired Start acknowledgement does not stop playback in a new session',async()=>{
 let current=true,session=true;const calls=[];
 const link={connected:true,command:async(group,op)=>{calls.push(op);if(op===0x13)return new Uint8Array(18);if(op===0x10){current=false;session=false;}return new Uint8Array();}};
 assert.equal(await switchTrack(link,{path:'/sdcard/a.wav'},{isCurrent:()=>current,isSessionCurrent:()=>session}),false);
 assert.deepEqual(calls,[0x11,0x13,0x10]);
});
