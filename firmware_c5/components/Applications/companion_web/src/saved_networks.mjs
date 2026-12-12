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


const PAGE_SIZE=6,SSID_BYTES=33;
export function parseSavedNetworks(data){
 if(data.length<2||data[0]>1||data[1]>PAGE_SIZE||data.length!==2+data[1]*SSID_BYTES||data[0]&&data[1]!==PAGE_SIZE)throw new Error('Invalid saved network list.');
 const names=[];
 for(let index=0;index<data[1];index++){
  const row=data.subarray(2+index*SSID_BYTES,2+(index+1)*SSID_BYTES),end=row.indexOf(0);
  if(end<1)throw new Error('Invalid saved network name.');
  names.push(new TextDecoder('utf-8',{fatal:true}).decode(row.subarray(0,end)));
 }
 return {more:!!data[0],names};
}
export async function listSavedNetworks(link,offset=0){
 if(!Number.isInteger(offset)||offset<0||offset>65535)throw new Error('Invalid network page.');
 return parseSavedNetworks(await link.command(1,0x62,Uint8Array.of(offset&255,offset>>8)));
}

export async function forgetSavedNetwork(link,name,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),now=()=>Date.now(),timeout=10000}={}){
 const bytes=new TextEncoder().encode(name);
 if(!bytes.length||bytes.length>=SSID_BYTES||bytes.includes(0))throw new Error('Invalid saved network name.');
 const ticket=await link.command(1,0x63,bytes);
 if(ticket.length!==4||!new DataView(ticket.buffer,ticket.byteOffset,ticket.byteLength).getUint32(0,true))throw new Error('Invalid deletion ticket.');
 const deadline=now()+timeout;
 for(;;){
  const status=await link.command(1,0x64,ticket);
  if(status.length!==5||status[0]>1)throw new Error('Invalid deletion status.');
  if(!status[0]){
   const error=new DataView(status.buffer,status.byteOffset,status.byteLength).getInt32(1,true);
   if(error)throw new Error(`Could not forget network (0x${(error>>>0).toString(16)}).`);
   return;
  }
  if(now()>=deadline)throw new Error('Deletion is still pending on Highboy. Refresh the list before retrying.');
  await wait(200);
 }
}
