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
import {encodeArchiveRequest,parseArchivePage,PortArchiveSession} from '../src/port_archive.mjs';
function page(kind,count=0){const data=new Uint8Array(26+[96,24,84,84,0][kind]*count);data.set([1,kind,0,0,0,count]);return data;}
test('archive payloads bound path, cursor and record sizes',()=>{
 const data=encodeArchiveRequest({kind:2,path:'scan.csv',host:{ip:'1.2.3.4',firstRecord:123,count:9}});assert.equal(new DataView(data.buffer).getUint32(10,true),123);
 for(const request of [{kind:5},{kind:0,path:'x'},{kind:1},{kind:1,path:'x'.repeat(96)},{kind:1,path:'a\0b'},{kind:0,cursor:-1},{kind:0,previous:1}])assert.throws(()=>encodeArchiveRequest(request));
 const bytes=page(2,1),view=new DataView(bytes.buffer);view.setUint16(42,53,true);bytes[44]=1;bytes[45]=1;assert.equal(parseArchivePage(bytes,2).rows[0].state,1);
 for(let size=0;size<bytes.length;size++)assert.throws(()=>parseArchivePage(bytes.slice(0,size),2));
 bytes[45]=3;assert.throws(()=>parseArchivePage(bytes,2));assert.throws(()=>parseArchivePage(page(1),0));
 const busy=page(0,1);busy[2]=1;assert.throws(()=>parseArchivePage(busy,0));
 const invalid=page(0,1);invalid.fill(65,26,74);assert.throws(()=>parseArchivePage(invalid,0));
});
test('lost delete acknowledgment never repeats deletion; close drains and can retry',async()=>{
 let release,fail=true;const calls=[];
 const session=new PortArchiveSession({command:async(_,op)=>{calls.push(op);if(op===0x74)return new Promise(resolve=>release=resolve);if(fail)throw new Error('Disconnected');return Uint8Array.of(0);}});
 const browsing=session.browse({kind:4,path:'scan.csv'});await Promise.resolve();await assert.rejects(session.browse({kind:4,path:'scan.csv'}),/active/);
 const closing=session.close();assert.deepEqual(calls,[0x74]);release();await browsing;await assert.rejects(closing,/Disconnected/);assert.equal(session.active,true);
 fail=false;await session.close();assert.deepEqual(calls,[0x74,0x76,0x76]);assert.equal(session.active,false);
});
test('page completion allows next request and pending cleanup is polled',async()=>{
 let closes=0;const session=new PortArchiveSession({command:async(_,op)=>op===0x75?page(0):op===0x76?Uint8Array.of(++closes<3?1:0):new Uint8Array()});
 await session.browse({kind:0});await session.page();assert.equal(session.active,false);await session.browse({kind:0,number:1});await session.close({wait:async()=>{}});assert.equal(closes,3);
});
