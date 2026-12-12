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

import {BleMonitorSession,parseAdvertisement} from './ble_monitor.mjs';
const GAEN_UUID=0xfd6f, DEVICE_LIMIT=100, TTL_MS=60000;
export function isExposureAdvertisement(data){
 if(!(data instanceof Uint8Array))return false;
 for(let pos=0;pos<data.length;){
  const size=data[pos];if(!size||pos+size>=data.length)break;
  const type=data[pos+1],begin=pos+2,end=pos+size+1;
  if(type===0x16&&begin+1<end&&((data[begin]|data[begin+1]<<8)===GAEN_UUID))return true;
  if(type===2||type===3)for(let i=begin;i+1<end;i+=2)if((data[i]|data[i+1]<<8)===GAEN_UUID)return true;
  pos=end;
 }
 return false;
}
export class BleExposureSession extends BleMonitorSession{
 constructor(link,clock=()=>performance.now()){super(link);this.clock=clock;this.devices=new Map();this.matches=0;this.overflow=0;}
 refresh(){const now=this.clock();for(const [key,record] of this.devices)if(now-record.lastSeen>TTL_MS)this.devices.delete(key);this.rows=[...this.devices.values()].sort((a,b)=>a.lastSeen-b.lastSeen);}
 accept(data){
  if(!this.used||this.closing||this.retired)return;
  let row;try{row=parseAdvertisement(data);}catch{this.invalid++;return;}
  this.received++;if(!isExposureAdvertisement(data.subarray(9,9+data[8])))return;
  this.matches++;this.refresh();const key=row.address;
  if(!this.devices.has(key)&&this.devices.size>=DEVICE_LIMIT){this.overflow++;return;}
  this.devices.set(key,{...row,lastSeen:this.clock()});this.refresh();
 }
}
