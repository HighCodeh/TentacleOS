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
import {WifiPcapCapture} from '../src/wifi_pcap.mjs';
function fragment(data,{total=data.length,offset=0,channel=6,rssi=-55,more=offset+data.length<total}={}){
 const bytes=new Uint8Array(8+data.length),v=new DataView(bytes.buffer);v.setInt8(0,rssi);bytes[1]=channel;v.setUint16(2,total,true);v.setUint16(4,offset,true);bytes[6]=data.length;bytes[7]=Number(more);bytes.set(data,8);return bytes;
}
test('fragmented native stream exports exact PCAP records, radiotap and receipt timestamps',async()=>{
 const capture=new WifiPcapCapture({now:()=>1700000000123});
 assert.equal(capture.accept(fragment([1,2],{total:4})),false);
 assert.equal(capture.accept(fragment([3,4],{total:4,offset:2})),true);
 const bytes=new Uint8Array(await capture.blob().arrayBuffer()),v=new DataView(bytes.buffer);
 assert.equal(bytes.length,59);assert.equal(v.getUint32(0,true),0xa1b2c3d4);assert.equal(v.getUint32(20,true),127);
 assert.equal(v.getUint32(24,true),1700000000);assert.equal(v.getUint32(28,true),123000);
 assert.equal(v.getUint32(32,true),19);assert.equal(v.getUint16(42,true),15);assert.equal(v.getUint16(50,true),2437);
 assert.equal(v.getInt8(54),-55);assert.deepEqual([...bytes.slice(55)],[1,2,3,4]);
});
test('gaps, duplicates, changed metadata and truncated final fragments discard partial records',()=>{
 for(const bad of [fragment([3],{total:4,offset:3}),fragment([3,4],{total:4,offset:2,rssi:-54}),fragment([3],{total:4,offset:2,more:false}),Uint8Array.of(0)]){
  const capture=new WifiPcapCapture();capture.accept(fragment([1,2],{total:4}));capture.accept(bad);assert.equal(capture.records.length,0);assert.equal(capture.partial,null);assert.equal(capture.discarded,1);
 }
});
test('new first fragment replaces partial frame and output owns its data',async()=>{
 const capture=new WifiPcapCapture();capture.accept(fragment([1],{total:4}));const packet=fragment([9],{channel:157});capture.accept(packet);packet.fill(0);
 const bytes=new Uint8Array(await capture.blob().arrayBuffer());assert.equal(bytes.at(-1),9);assert.equal(new DataView(bytes.buffer).getUint16(50,true),5785);assert.equal(capture.discarded,1);
});
test('byte and packet bounds freeze capture without retaining additional data',()=>{
 for(const options of [{maxBytes:56},{maxPackets:1}]){
  const capture=new WifiPcapCapture(options);capture.accept(fragment([1]));assert.equal(capture.full,true);const size=capture.bytes;
  for(let i=0;i<100;i++)capture.accept(fragment([2]));assert.equal(capture.records.length,1);assert.equal(capture.bytes,size);assert.equal(capture.partial,null);
 }
 const capture=new WifiPcapCapture({maxBytes:24});capture.accept(fragment([1]));assert.equal(capture.full,true);assert.equal(capture.records.length,0);
});
test('invalid channel, time, size and flags never become valid PCAP records',()=>{
 for(const [packet,now] of [[fragment([1],{channel:0}),()=>0],[fragment([1]),()=>NaN],[fragment([1],{total:2347}),()=>0]]){
  const capture=new WifiPcapCapture({now});capture.accept(packet);assert.equal(capture.records.length,0);
 }
 assert.throws(()=>new WifiPcapCapture({maxBytes:Infinity}));assert.throws(()=>new WifiPcapCapture({maxPackets:0}));
});
