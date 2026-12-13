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
import {sdCaptureSuite,validateCapturePcap,validateCaptureDuration} from './webui_sd_capture.mjs';
function pcap(){const bytes=new Uint8Array(24),v=new DataView(bytes.buffer);v.setUint32(0,0xa1b2c3d4,true);v.setUint16(4,2,true);v.setUint16(6,4,true);v.setUint32(16,65535,true);v.setUint32(20,127,true);return bytes;}
function fixture(){
 const link=new EventTarget(),calls=[],reports=[],file=pcap();let id=0,closed=0;
 link.connected=true;link.close=async()=>{closed++;link.connected=false;};
 const status=state=>{const bytes=new Uint8Array(273),v=new DataView(bytes.buffer);v.setUint32(0,id,true);bytes[4]=state;v.setBigUint64(9,BigInt(file.length),true);bytes.set(new TextEncoder().encode('/sdcard/wifi/loot/pcaps/beacon_'+id+'.pcap'),17);return bytes;};
 link.command=async(cat,op,data)=>{
  calls.push(op);if(op===0xb0){assert.deepEqual([...data],[1]);return Uint8Array.of(++id,0,0,0);}
  if(op===0xb1||op===0xb2){assert.equal(new DataView(data.buffer,data.byteOffset,4).getUint32(0,true),id);return status(op===0xb1?2:4);}
  if(op===0x42){const v=new DataView(data.buffer,data.byteOffset,data.byteLength);return file.slice(v.getUint32(0,true),v.getUint32(0,true)+v.getUint16(4,true));}
  throw Error('Unexpected command');
 };
 return {link,calls,reports,file,options:{wait:async()=>{},report:value=>reports.push(value)},get closed(){return closed;}};
}
test('two beacon rounds stop with matching ticket before downloading header-only PCAP; never delete',async()=>{
 const f=fixture();await sdCaptureSuite(f.link,f.options);assert.equal(f.reports.length,2);assert(f.reports.every(x=>x.records===0&&x.bytes===24&&x.retained));
 assert.deepEqual(f.calls,[0xb0,0xb1,0xb2,0x42,0xb0,0xb1,0xb2,0x42]);assert.equal(f.closed,0);
});
test('PCAP validates complete records and rejects truncated bounds',()=>{
 const bytes=new Uint8Array(44);bytes.set(pcap());const v=new DataView(bytes.buffer);v.setUint32(32,4,true);v.setUint32(36,4,true);assert.equal(validateCapturePcap(bytes).records,1);
 assert.throws(()=>validateCapturePcap(bytes.slice(0,43)),/bounds/);assert.throws(()=>validateCapturePcap(bytes.slice(0,30)),/header/);
});
test('lost session stops further commands; next round and download never run',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op,data)=>{if(op===0xb1){f.link.connected=false;throw Error('Session lost');}return command(cat,op,data);};
 await assert.rejects(sdCaptureSuite(f.link,f.options),/lost/);assert.deepEqual(f.calls,[0xb0]);assert.equal(f.reports.length,0);
});
test('unconfirmed STOP closes session and does not report a successful capture',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op,data)=>{if(op===0xb2)throw Error('Stop failed');return command(cat,op,data);};
 await assert.rejects(sdCaptureSuite(f.link,f.options),/Stop failed/);assert.equal(f.closed,1);assert.equal(f.reports.length,0);
});

test('explicit five-second capture records the requested duration in each round',async()=>{
 const f=fixture(),waits=[];await sdCaptureSuite(f.link,{...f.options,captureMs:5000,wait:async ms=>waits.push(ms)});
 assert.deepEqual(waits,[5000,5000]);assert(f.reports.every(value=>value.captureMs===5000));
});
test('duration validates bounds before opening files or starting radio',async()=>{
 for(const value of [undefined,null,0,999,10001,-1,1.5,NaN,Infinity,'5000']){
  assert.throws(()=>validateCaptureDuration(value),/1000 to 10000/);
  if(value===undefined)continue;
  const f=fixture();await assert.rejects(sdCaptureSuite(f.link,{...f.options,captureMs:value}),/1000 to 10000/);assert.deepEqual(f.calls,[]);
 }
 assert.equal(validateCaptureDuration(1000),1000);assert.equal(validateCaptureDuration(10000),10000);
});
