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

const fields=[['name',24],['proto',16],['uid',24],['bits',28]];
export function encodeTagRecord(card){
 const out=new Uint8Array(92);let offset=0;
 for(const [key,size] of fields){const text=card[key];if(typeof text!=='string'||!text.length||text.includes('\0'))throw new Error('Fill every tag field.');const bytes=new TextEncoder().encode(text);if(bytes.length>=size)throw new Error(`${key} is too long (maximum ${size-1} bytes).`);out.set(bytes,offset);offset+=size;}
 return out;
}
export function parseTagLibrary(data){
 if(!data.length||data[0]>16||data.length!==1+data[0]*96)throw new Error('Invalid RFID session library.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),rows=[],ids=new Set();let offset=1;
 for(let i=0;i<data[0];i++){
  const card={id:view.getUint32(offset,true)};offset+=4;
  if(!card.id||ids.has(card.id))throw new Error('Invalid RFID record ID.');ids.add(card.id);
  for(const [key,size] of fields){const bytes=data.subarray(offset,offset+size),end=bytes.indexOf(0);if(end<1)throw new Error('Invalid RFID record text.');card[key]=new TextDecoder('utf-8',{fatal:true}).decode(bytes.subarray(0,end));offset+=size;}
  rows.push(card);
 }
 return rows;
}
export function encodeTagID(id){
 if(!Number.isInteger(id)||id<1||id>0xffffffff)throw new Error('Invalid tag ID.');
 const bytes=new Uint8Array(4);new DataView(bytes.buffer).setUint32(0,id,true);return bytes;
}
