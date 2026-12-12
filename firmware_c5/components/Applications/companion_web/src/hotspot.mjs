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


const GET=0x77,SAVE=0x78,STATUS=0x79;
const encoder=new TextEncoder(),decoder=new TextDecoder('utf-8',{fatal:true});
export function parseHotspotPreset(data){
 if(data.length!==53||data[0]!==1||data[1]<1||data[1]>32||data[2]<1||data[2]>8||data[3]>1||data[4]>1)throw new Error('Invalid hotspot preferences.');
 const ip=data.subarray(5,21),end=ip.indexOf(0);if(end<0)throw new Error('Invalid hotspot address.');
 return {ssid:decoder.decode(data.subarray(21,21+data[1])),maxClients:data[2],hasPassword:!!data[3],enabled:!!data[4],ip:decoder.decode(ip.subarray(0,end))};
}
export function encodeHotspotPreset({ssid,passwordMode,password='',maxClients,ip=''}){
 const name=encoder.encode(ssid),pass=encoder.encode(password),address=encoder.encode(ip);
 if(![0,1,2].includes(passwordMode)||!Number.isInteger(maxClients)||maxClients<1||maxClients>8||name.length<1||name.length>32||name.includes(0)||pass.includes(0)||address.includes(0)||address.length>15||
 (passwordMode===1?pass.length<8||pass.length>63:pass.length!==0)||
 (ip!==''&&(!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)||ip.split('.').some(part=>Number(part)>255))))throw new Error('Check SSID (1–32 bytes), password (8–63 bytes), client limit (1–8) and IPv4 address.');
 const data=new Uint8Array(5+name.length+pass.length+address.length);data.set([passwordMode,maxClients,name.length,pass.length,address.length]);data.set(name,5);data.set(pass,5+name.length);data.set(address,5+name.length+pass.length);return data;
}
export async function readHotspotPreset(link){return parseHotspotPreset(await link.command(1,GET));}
export async function saveHotspotPreset(link,config,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),isCancelled=()=>false}={}){
 const ticket=await link.command(1,SAVE,encodeHotspotPreset(config));if(ticket.length!==4||new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true)===0)throw new Error('Invalid save ticket. Do not resubmit automatically.');
 for(let attempt=0;attempt<60;attempt++){
  if(isCancelled())return false;
  const data=await link.command(1,STATUS,ticket);if(data.length!==6||data[0]>1||data[1]!==0)throw new Error('Invalid deferred save result.');
  if(!data[0]){const error=new DataView(data.buffer,data.byteOffset,6).getInt32(2,true);if(error!==0)throw new Error('Hotspot save failed: 0x'+(error>>>0).toString(16));return true;}
  await wait(250);
 }
 throw new Error('Save confirmation timed out. Refresh preferences before retrying.');
}
