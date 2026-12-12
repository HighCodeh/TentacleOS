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

const decode = bytes => new TextDecoder().decode(bytes);
function zeroString(data){const end=data.indexOf(0);return decode(end<0?data:data.slice(0,end));}
function mac(data){return Array.from(data,byte=>byte.toString(16).padStart(2,'0')).join(':').toUpperCase();}
export function parseWifi(data){
  if(data.length!==49)throw new Error('Unsupported Wi-Fi result format.');
  const auth=['Open','WEP','WPA-PSK','WPA2-PSK','WPA/WPA2','WPA2 Enterprise','WPA3-PSK','WPA2/WPA3','WAPI','OWE','WPA3 Enterprise'];
  const rssi=new DataView(data.buffer,data.byteOffset,data.byteLength).getInt8(6);
  const features=[];if(data[12]&8)features.push('Wi-Fi 6');if(data[12]&32)features.push('WPS');
  features.push(data[7]>14?'5 GHz':'2.4 GHz');
  return [`${zeroString(data.slice(16,49))||'Hidden network'} · ${mac(data.slice(0,6))}`,`${rssi} dBm`,String(data[7]),auth[data[9]]||`Auth ${data[9]}`,features.join(' · ')];
}
export function parseBluetooth(data){
  if(data.length!==172)throw new Error('Unsupported Bluetooth result format.');
  const rssi=new DataView(data.buffer,data.byteOffset,data.byteLength).getInt32(168,true);
  return [`${zeroString(data.slice(0,32))||'Unnamed device'} · ${mac(data.slice(160,166).reverse())}`,`${rssi} dBm`,data[166]?'Random':'Public',zeroString(data.slice(32,160))||'Not advertised'];
}

export function parseWifiIdentity(data){
 if(data.length!==19 || data[0]>1)throw new Error('Invalid network identity.');
 const ip=offset=>Array.from(data.subarray(offset,offset+4)).join('.');
 return {interface:data[0],mac:mac(data.subarray(1,7)),ip:ip(7),netmask:ip(11),gateway:ip(15)};
}

export function parseBluetoothIdentity(data){
 if(data.length!==10 || data[6]>1 || data[7]>1 || (data[6] && !data[7]))throw new Error('Invalid Bluetooth identity.');
 return {mac:mac(data.slice(0,6).reverse()),running:Boolean(data[6]),initialized:Boolean(data[7]),connections:new DataView(data.buffer,data.byteOffset,10).getUint16(8,true)};
}

export function parseHotspotStatus(data){
 if(data.length!==38||data[0]!==1||data[1]>32||data[5]>1)throw new Error('Invalid hotspot status.');
 const auth=['Open','WEP','WPA-PSK','WPA2-PSK','WPA/WPA2','WPA2 Enterprise','WPA3-PSK','WPA2/WPA3','WAPI','OWE','WPA3 Enterprise'];
 return {ssid:decode(data.subarray(6,6+data[1])),channel:data[2],security:auth[data[3]]||`Auth ${data[3]}`,maxClients:data[4],hidden:!!data[5]};
}
