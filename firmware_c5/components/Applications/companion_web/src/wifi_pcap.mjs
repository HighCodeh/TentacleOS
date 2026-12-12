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


const FRAME_MAX=2346, HEADER_BYTES=8, RECORD_BYTES=16, RADIOTAP_BYTES=15;
const LIMIT_BYTES=8*1024*1024, LIMIT_PACKETS=32768;

// The transport has no capture timestamp; use browser receipt time, never invent device time.
export class WifiPcapCapture {
 constructor({now=()=>Date.now(),maxBytes=LIMIT_BYTES,maxPackets=LIMIT_PACKETS}={}) {
  if(!Number.isInteger(maxBytes)||maxBytes<24||maxBytes>LIMIT_BYTES||!Number.isInteger(maxPackets)||maxPackets<1||maxPackets>LIMIT_PACKETS)throw Error('Invalid capture limits.');
  this.now=now;this.maxBytes=maxBytes;this.maxPackets=maxPackets;this.bytes=24;this.records=[];this.discarded=0;this.full=false;this.partial=null;
 }
 discard(){if(this.partial)this.discarded++;this.partial=null;}
 accept(bytes){
  if(this.full)return false;
  if(!(bytes instanceof Uint8Array)||bytes.length<HEADER_BYTES){this.discard();return false;}
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),total=view.getUint16(2,true),offset=view.getUint16(4,true),length=bytes[6],flags=bytes[7];
  if(!total||total>FRAME_MAX||!length||bytes.length!==HEADER_BYTES+length||offset+length>total||flags>1||!!flags!==(offset+length<total)){
   this.discard();return false;
  }
  if(offset===0){this.discard();this.partial={data:new Uint8Array(total),have:0,rssi:view.getInt8(0),channel:bytes[1],time:this.now()};}
  const frame=this.partial;
  if(!frame||frame.data.length!==total||frame.have!==offset||frame.rssi!==view.getInt8(0)||frame.channel!==bytes[1]){this.discard();return false;}
  frame.data.set(bytes.subarray(HEADER_BYTES),offset);frame.have+=length;
  if(flags)return false;
  this.partial=null;
  const channel=frame.channel,frequency=channel===14?2484:channel>=1&&channel<=13?2407+channel*5:channel>=32&&channel<=177?5000+channel*5:0;
  if(!frequency||!Number.isFinite(frame.time)||frame.time<0||frame.time/1000>0xffffffff){this.discarded++;return false;}
  const size=RECORD_BYTES+RADIOTAP_BYTES+total;
  if(this.bytes+size>this.maxBytes||this.records.length>=this.maxPackets){this.full=true;this.discarded++;return false;}
  const record=new Uint8Array(size),header=new DataView(record.buffer),seconds=Math.floor(frame.time/1000);
  header.setUint32(0,seconds,true);header.setUint32(4,Math.floor((frame.time-seconds*1000)*1000),true);
  header.setUint32(8,RADIOTAP_BYTES+total,true);header.setUint32(12,RADIOTAP_BYTES+total,true);
  header.setUint16(18,RADIOTAP_BYTES,true);header.setUint32(20,0x2a,true);
  // C5 promiscuous frames include FCS, matching the native P4 radiotap writer.
  record[24]=0x10;header.setUint16(26,frequency,true);header.setUint16(28,channel>=32?0x100:0x80,true);header.setInt8(30,frame.rssi);
  record.set(frame.data,RECORD_BYTES+RADIOTAP_BYTES);this.records.push(record);this.bytes+=size;
  if(this.records.length===this.maxPackets||this.bytes===this.maxBytes)this.full=true;
  return true;
 }
 blob(){
  const bytes=new Uint8Array(24),header=new DataView(bytes.buffer);
  header.setUint32(0,0xa1b2c3d4,true);header.setUint16(4,2,true);header.setUint16(6,4,true);
  header.setUint32(16,FRAME_MAX+RADIOTAP_BYTES,true);header.setUint32(20,127,true);
  return new Blob([bytes,...this.records],{type:'application/vnd.tcpdump.pcap'});
 }
}
