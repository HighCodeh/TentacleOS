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

export function parseBattery(data) {
 if(!(data instanceof Uint8Array)||data.length<17||data[0]!==1||(data[1]&~31)||data[3]!==0||data[16]>63||data.length!==17+data[16]||(data[2]>100&&data[2]!==255))throw new Error('Invalid battery status.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),flags=data[1];
 return {valid:!!(flags&1),soc:(flags&1)&&data[2]!==255?data[2]:null,estimated:!!(flags&8),requested:!!(flags&16),
  voltage:flags&4?view.getUint16(4,true):null,current:flags&2?view.getInt16(6,true):null,
  selected:view.getUint16(8,true),effective:view.getUint16(10,true),age:view.getUint32(12,true),
  status:new TextDecoder('utf-8',{fatal:true}).decode(data.slice(17))};
}

export async function requestCharging(link,enabled){
 if(typeof enabled!=='boolean')throw Error('Invalid charging request.');
 const requested=Number(enabled),reply=await link.command(0,0x78,Uint8Array.of(requested));
 if(!(reply instanceof Uint8Array)||reply.length!==1||reply[0]!==requested)throw Error('Charging request was not confirmed. Refresh battery status before retrying.');
}
