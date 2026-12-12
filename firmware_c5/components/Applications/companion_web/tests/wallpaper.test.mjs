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
import {encodeWallpaper,parseWallpaper,WallpaperSession} from '../src/wallpaper.mjs';
const makeLink=command=>Object.assign(new EventTarget(),{connected:true,command});
const config={kind:2,fit:0,dim:20,motion:true,path:'/sdcard/wallpapers/picture.png'};
test('wallpaper settings require a bounded direct media path',()=>{
 assert.deepEqual(parseWallpaper(encodeWallpaper(config)),config);
 for(const changes of [{kind:3},{fit:2},{dim:81},{motion:1},{path:'/sdcard/other/a.png'},{path:'/sdcard/wallpapers/../a.png'},{path:'/sdcard/wallpapers/a.txt'},{kind:0}])assert.throws(()=>encodeWallpaper({...config,...changes}));
 const data=encodeWallpaper(config);data[4]++;assert.throws(()=>parseWallpaper(data));
});
test('wallpaper close drains start and waits for decoder cleanup',async()=>{
 let accept,checks=0;const calls=[];const session=new WallpaperSession(makeLink(async(_,op)=>{calls.push(op);if(op===0x71)return new Promise(resolve=>accept=resolve);return Uint8Array.of(++checks<2?1:0);}));
 const start=session.start(config);await Promise.resolve();const close=session.close({wait:async()=>{}});assert.deepEqual(calls,[0x71]);accept(Uint8Array.of(1,0,0,0));await start;await close;assert.deepEqual(calls,[0x71,0x73,0x73]);assert.equal(session.attempted,false);
});
test('wallpaper persistence errors and failed cleanup remain observable',async()=>{
 let fail=true;const session=new WallpaperSession(makeLink(async(_,op)=>{if(op===0x71)return Uint8Array.of(1,0,0,0);if(op===0x72)return Uint8Array.of(0,255,255,255,255);if(fail)throw Error('timeout');return Uint8Array.of(0);}));
 await session.start(config);assert.deepEqual(await session.status(),{pending:false,error:-1});await assert.rejects(session.close(),/timeout/);assert.equal(session.attempted,true);fail=false;await session.close();assert.equal(session.attempted,false);
});

for(const operation of ['queued start','pending start','cleanup retry'])test(`wallpaper retires ${operation} across reconnect`,async()=>{
 let resolve;const calls=[];
 const link=makeLink(async(_,op)=>{calls.push(op);if(op===0x71)return new Promise(done=>resolve=done);if(op===0x73)return Uint8Array.of(1);return encodeWallpaper(config);});
 const session=new WallpaperSession(link);
 if(operation==='queued start'){
  const pending=session.start(config);link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
  await assert.rejects(pending,/disconnected/);assert.deepEqual(calls,[]);
 }else{
  const pending=session.start(config);await Promise.resolve();
  if(operation==='pending start'){
   link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
   resolve(Uint8Array.of(1,0,0,0));await assert.rejects(pending,/disconnected/);
   assert.deepEqual(calls,[0x71]);
  }else{
   resolve(Uint8Array.of(1,0,0,0));await pending;
   await assert.rejects(session.close({wait:async()=>{link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;}}),/disconnected/);
   assert.deepEqual(calls,[0x71,0x73]);
  }
 }
 await assert.rejects(session.get(),/disconnected/);
 await assert.rejects(session.close(),/disconnected/);
});
