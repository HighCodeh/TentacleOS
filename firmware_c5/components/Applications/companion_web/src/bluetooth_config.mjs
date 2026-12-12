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


export function parseBluetoothConfig(data){
 if(data.length!==35)throw new Error('Invalid Bluetooth settings.');
 const end=data.subarray(0,32).indexOf(0),nameLimit=data[33],peerLimit=data[34];
 if(nameLimit<1||nameLimit>31||peerLimit<1||end<1||end>nameLimit||data[32]<1||data[32]>peerLimit)throw new Error('Invalid Bluetooth setting limits.');
 return {name:new TextDecoder('utf-8',{fatal:true}).decode(data.subarray(0,end)),maxPeers:data[32],nameLimit,peerLimit};
}
export function encodeBluetoothConfig(name,maxPeers,limits){
 const bytes=new TextEncoder().encode(name);
 if(!bytes.length||bytes.includes(0)||bytes.length>limits.nameLimit||bytes.length>31)throw new Error(`Bluetooth name must use 1–${limits.nameLimit} UTF-8 bytes.`);
 if(!Number.isInteger(maxPeers)||maxPeers<1||maxPeers>limits.peerLimit)throw new Error('Choose a supported connection limit.');
 const data=new Uint8Array(33);data.set(bytes);data[32]=maxPeers;return data;
}

export function parseBluetoothPreset(data){
 if(data.length!==38||data[0]!==1||data[1]<1||data[1]>31||data[3]>1||data[4]>1||data[5]<1||data[5]>31||data[6]<1||data[1]>data[5]||data[2]<1||data[2]>data[6])throw new Error('Invalid Bluetooth preferences.');
 const name=data.subarray(7,7+data[1]);if(name.includes(0))throw new Error('Invalid Bluetooth name.');
 return {name:new TextDecoder('utf-8',{fatal:true}).decode(name),maxPeers:data[2],advertising:!!data[3],enabled:!!data[4],nameLimit:data[5],peerLimit:data[6]};
}
export function encodeBluetoothPreset(config,limits){
 const validated=encodeBluetoothConfig(config.name,config.maxPeers,limits);
 if(typeof config.advertising!=='boolean')throw new Error('Choose Bluetooth visibility.');
 const length=new TextEncoder().encode(config.name).length;
 const data=new Uint8Array(3+length);data.set([length,config.maxPeers,Number(config.advertising)]);data.set(validated.subarray(0,length),3);return data;
}
export async function readBluetoothPreset(link){return parseBluetoothPreset(await link.command(2,0x7d));}
export async function saveBluetoothPreset(link,config,limits,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),isCancelled=()=>false}={}){
 const ticket=await link.command(2,0x7e,encodeBluetoothPreset(config,limits));
 if(ticket.length!==4||new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true)===0)throw new Error('Invalid save ticket. Refresh preferences before retrying.');
 for(let attempt=0;attempt<60;attempt++){
  if(isCancelled())return false;
  const data=await link.command(2,0x80,ticket);
  if(data.length!==6||data[0]>1||data[1]!==0)throw new Error('Invalid deferred Bluetooth save result.');
  if(!data[0]){
   const error=new DataView(data.buffer,data.byteOffset,6).getInt32(2,true);
   if(error!==0)throw new Error('Bluetooth save failed: 0x'+(error>>>0).toString(16));
   return true;
  }
  await wait(250);
 }
 throw new Error('Save confirmation timed out. Refresh preferences before retrying.');
}
