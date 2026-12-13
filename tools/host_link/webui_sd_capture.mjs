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


import assert from 'node:assert/strict';
import {parseWifiSdCapture} from '../../firmware_c5/components/Applications/companion_web/src/wifi_sd_capture.mjs';
import {downloadFile} from '../../firmware_c5/components/Applications/companion_web/src/files.mjs';
const ROUNDS=2,WAIT_MS=250,START_POLLS=40,STOP_POLLS=60,MAX_BYTES=4*1024*1024;
const DEFAULT_CAPTURE_MS=1000,MAX_CAPTURE_MS=10000;
export function validateCaptureDuration(value){
 assert(Number.isInteger(value)&&value>=DEFAULT_CAPTURE_MS&&value<=MAX_CAPTURE_MS,'Capture duration must be an integer from 1000 to 10000 ms');return value;
}
export function validateCapturePcap(bytes){
 assert(bytes.length>=24,'PCAP header missing');const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 assert.equal(view.getUint32(0,true),0xa1b2c3d4,'Invalid PCAP magic');
 assert.equal(view.getUint16(4,true),2,'Invalid PCAP major');assert.equal(view.getUint16(6,true),4,'Invalid PCAP minor');
 const snaplen=view.getUint32(16,true);assert(snaplen>0&&snaplen<=65535,'Invalid PCAP snaplen');assert.equal(view.getUint32(20,true),127,'Invalid PCAP radiotap link type');
 let offset=24,records=0;
 while(offset<bytes.length){
  assert(bytes.length-offset>=16,'Truncated PCAP record header');const captured=view.getUint32(offset+8,true),original=view.getUint32(offset+12,true);
  assert(view.getUint32(offset+4,true)<1000000,'Invalid PCAP timestamp');
  assert(captured<=snaplen&&captured<=original&&captured<=bytes.length-offset-16,'Invalid PCAP record bounds');
  offset+=16+captured;records++;
 }
 return {bytes:bytes.length,records};
}
export async function sdCaptureSuite(link,{captureMs=DEFAULT_CAPTURE_MS,wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),report=value=>console.log(JSON.stringify(value))}={}){
 validateCaptureDuration(captureMs);
 for(let round=1;round<=ROUNDS;round++){
  assert(link.connected,'Session lost before SD capture');let ticket=null,finalState;
  const parse=bytes=>{const state=parseWifiSdCapture(bytes);if(ticket)assert.equal(state.ticket,new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true),'Capture ticket changed');assert.equal(state.error,0,'SD capture reported an error');return state;};
  try{
   const reply=await link.command(1,0xb0,Uint8Array.of(1));assert.equal(reply.length,4,'Invalid capture ticket');assert(new DataView(reply.buffer,reply.byteOffset,4).getUint32(0,true),'Empty capture ticket');ticket=reply.slice();
   let recording=false;
   for(let poll=0;poll<START_POLLS;poll++){
    assert(link.connected,'Session lost during SD capture');const state=parse(await link.command(1,0xb1,ticket));
    if(state.state===2){recording=true;break;}assert(state.pending,'Capture ended before recording');await wait(WAIT_MS);
   }
   assert(recording,'SD capture did not enter recording');await wait(captureMs);
  }finally{
   if(link.connected){
    try{
     for(let poll=0;poll<STOP_POLLS;poll++){
      finalState=parse(await link.command(1,0xb2,ticket??new Uint8Array()));
      if(!finalState.pending)break;await wait(WAIT_MS);
     }
     assert(finalState&&!finalState.pending&&finalState.state===4,'SD capture cleanup not confirmed');
    }catch(error){await link.close();throw error;}
   }
  }
  assert(link.connected,'Session lost; capture cleanup delegated to firmware');
  assert(/^\/sdcard\/wifi\/[A-Za-z0-9_./-]+\.pcap$/.test(finalState.path)&&!finalState.path.includes('..'),'Unsafe capture path');
  assert(finalState.bytes>=24&&finalState.bytes<=MAX_BYTES,'Capture exceeds bounded acceptance download');
  const blob=await downloadFile(link,finalState.path,finalState.bytes,()=>{},()=>false);
  const evidence=validateCapturePcap(new Uint8Array(await blob.arrayBuffer()));
  report({suite:'sd-capture',round,ok:true,filter:'beacons',captureMs,path:finalState.path,...evidence,retained:true});
 }
}
