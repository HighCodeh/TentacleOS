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

const protocols=['ISO 14443-3 A','ISO 14443-3 B','ISO-DEP A','ISO-DEP B','FeliCa','ISO 15693','MIFARE Classic','MIFARE Ultralight','MIFARE Plus','MIFARE DESFire','ST25TB','SLIX','Texkom'];
const hex=bytes=>Array.from(bytes,b=>b.toString(16).padStart(2,'0').toUpperCase()).join(' ');
export function parseTag(category,data){
 if(data.length===1&&data[0]===0)return null;
 if(data[0]!==1)throw new Error('Invalid tag response.');
 if(category===0x13){
  if(data.length!==9||data[6]>1)throw new Error('Invalid LF tag response.');
  const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
  return [['Protocol','EM4100 / EM4102'],['Frequency','125 kHz'],['Identifier',hex(data.slice(1,6))],['Identifier size','40 bits'],['Signal polarity',data[6]?'Inverted':'Normal'],['Samples used',String(view.getUint16(7,true))]];
 }
 if(category!==0x12||data.length!==17||data[1]>3||data[3]<1||data[3]>10)throw new Error('Invalid NFC response.');
 const names=['UID','PUPI','IDm','UID'];
 const rows=[['Technology',['ISO 14443 A','ISO 14443 B','FeliCa','ISO 15693'][data[1]]],['Protocol',protocols[data[2]]??`Unknown (${data[2]})`],[names[data[1]],hex(data.slice(4,4+data[3]))],['Identifier size',`${data[3]} bytes`]];
 if(data[1]===0)rows.push(['ATQA',hex(data.slice(14,16))],['SAK',hex(data.slice(16))]);
 if(data[1]===1)rows.push(['Identifier lifetime','PUPI can change between activations']);
 return rows;
}
export function parseAntennaStatus(data){
 if(data.length!==2||data[0]>1||data[1]>2)throw new Error('Invalid antenna status.');
 return {pending:!!data[0],stage:['Idle','LF RFID','NFC'][data[1]]};
}
export function renderTag(container,rows){
 container.replaceChildren();
 if(!rows)return;
 const details=document.createElement('dl');details.className='details';
 for(const [label,value] of rows){
  const row=document.createElement('div'),term=document.createElement('dt'),description=document.createElement('dd');
  term.textContent=label;description.textContent=value;row.append(term,description);details.append(row);
 }
 container.append(details);
}
