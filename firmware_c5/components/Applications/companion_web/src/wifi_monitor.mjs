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


const STATS_BYTES=254;
export function parseWifiMonitor(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==STATS_BYTES||bytes[13]>1||bytes[14]>1)throw Error('Invalid Wi-Fi monitor statistics.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),u32=offset=>view.getUint32(offset,true);
 return {packets:u32(0),deauths:u32(4),bufferBytes:u32(8),handshake:!!bytes[13],pmkid:!!bytes[14],
  beacons:u32(15),probeRequests:u32(19),probeResponses:u32(23),data:u32(27),control:u32(31),management:u32(35),
  band2:u32(39),band5:u32(43),accessPoints:u32(47),channel:bytes[51],rssi:view.getInt8(52),
  channels:Array.from({length:39},(_,i)=>({packets:u32(53+i*4),peak:view.getInt8(209+i)}))};
}
export class WifiMonitorSession{
 constructor(link){
  this.link=link;this.tail=Promise.resolve();this.used=false;this.closing=false;this.id=0;this.retired=false;
  this.onDisconnect=()=>{this.retired=true;link.removeEventListener?.('disconnected',this.onDisconnect);};
 }
 async command(category,op,payload){
  if(this.retired||!this.link.connected)throw Error('Monitor connection ended.');
  const response=await this.link.command(category,op,payload);
  if(this.retired||!this.link.connected)throw Error('Monitor connection ended.');
  return response;
 }
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 start(record=false){
  if(this.used||this.closing||this.retired||!this.link.connected)return Promise.reject(Error('Monitor cannot start in this state.'));
  this.used=true;this.link.addEventListener?.('disconnected',this.onDisconnect);
  return this.queue(async()=>{
   const bytes=await this.command(1,0x25,Uint8Array.of(4,0,record?0:1,0,1));
   if(bytes.length!==4)throw Error('Invalid monitor acknowledgement. Stop to recover.');
   this.id=new DataView(bytes.buffer,bytes.byteOffset,4).getUint32(0,true);
   if(!this.id)throw Error('Invalid monitor session. Stop to recover.');
  });
 }
 read(){
  if(!this.id||this.closing||this.retired||!this.link.connected)return Promise.reject(Error('Monitor is not available.'));
  return this.queue(async()=>{
   const heartbeat=new Uint8Array(8);new DataView(heartbeat.buffer).setUint32(0,this.id,true);
   const alive=await this.command(0xff,0xf0,heartbeat);
   if(alive.length!==1||alive[0]!==1)throw Error('Monitor session ended. Stop and start again.');
   if(this.closing||!this.link.connected)return null;
   return parseWifiMonitor(await this.command(0,5,Uint8Array.of(0xee,0xee)));
  });
 }
 async stop(){
  this.closing=true;await this.tail;
  if(this.used&&!this.retired&&this.link.connected){
   await this.queue(async()=>{
    if(this.retired||!this.link.connected)return;
    const request=new Uint8Array(4);new DataView(request.buffer).setUint32(0,this.id,true);
    try{
     const reply=await this.command(0xff,0xf2,request);
     if(reply.length)throw Error('Unexpected stop acknowledgement. Retry Stop.');
    }catch(error){if(!this.retired&&this.link.connected)throw error;}
   });
  }
  this.used=false;this.link.removeEventListener?.('disconnected',this.onDisconnect);
 }
}
