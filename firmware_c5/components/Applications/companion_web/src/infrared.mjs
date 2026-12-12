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

export const irProtocols=['Unknown','NEC','Samsung','RC6','RC5','Sony','LG','JVC','Denon','Panasonic','RCA','Pioneer','NEC42'];
export function parseIrLibrary(data){
  if(data.length<3)throw new Error('Invalid IR library.');
  const view=new DataView(data.buffer,data.byteOffset,data.byteLength),total=view.getUint16(0,true),count=data[2],rows=[];
  let offset=3;
  if(count>32)throw new Error('Too many IR library rows.');
  for(let i=0;i<count;i++){
    if(offset+17>data.length)throw new Error('Incomplete IR signal.');
    const index=view.getUint16(offset,true),length=data[offset+16];
    if(index>=total||!length||length>32||offset+17+length>data.length)throw new Error('Invalid IR signal metadata.');
    rows.push({index,raw:!!data[offset+2],protocol:irProtocols[data[offset+3]]||'Unknown',frequency:view.getUint32(offset+4,true),address:view.getUint32(offset+8,true),command:view.getUint32(offset+12,true),name:new TextDecoder().decode(data.slice(offset+17,offset+17+length))});
    offset+=17+length;
  }
  if(offset!==data.length)throw new Error('Unexpected IR library bytes.');
  return {total,rows};
}

export function parseIrCapture(frame){
  if(![10,12].includes(frame.length)||frame[0]===0||frame[0]>=irProtocols.length||frame[9]>1||
     (frame.length===12&&(frame[10]>1||(frame[0]===5&&![0,12,15,20].includes(frame[11])))))
    throw new Error('Invalid decoded infrared capture.');
  const view=new DataView(frame.buffer,frame.byteOffset,frame.byteLength);
  const address=view.getUint32(1,true),command=view.getUint32(5,true);
  let protocol=irProtocols[frame[0]];
  if(frame[0]===1&&(frame[10]||address>255||command>255))protocol='NEC extended';
  if(frame[0]===4&&command>63)protocol='RC5X';
  const rows=[['Protocol',protocol],['Address',`0x${address.toString(16).toUpperCase().padStart(8,'0')}`],
    ['Command',`0x${command.toString(16).toUpperCase().padStart(8,'0')}`],['Repeat',frame[9]?'Yes':'No']];
  if(frame[0]===5&&frame[11])rows.push(['Data bits',String(frame[11])]);
  return {protocol,rows};
}

export function serializeIrCapture(frame,name){
  if(!/^[A-Za-z0-9_-]{1,31}$/.test(name)||![10,12].includes(frame.length))throw new Error('Invalid infrared capture.');
  const view=new DataView(frame.buffer,frame.byteOffset,frame.byteLength);
  const address=view.getUint32(1,true),command=view.getUint32(5,true);
  const names={1:(frame[10]||address>255||command>255)?'NECext':'NEC',2:'Samsung32',3:'RC6',4:command>63?'RC5X':'RC5',5:frame[11]===20?'SIRC20':frame[11]===15?'SIRC15':frame[11]===12?'SIRC':address>255?'SIRC20':address>31?'SIRC15':'SIRC',9:'Kaseikyo',10:'RCA',11:'Pioneer',12:'NEC42'};
  const protocol=names[frame[0]];
  if(!protocol)throw new Error('This protocol requires RAW export; decoded export is unavailable.');
  const bytes=data=>Array.from(data,byte=>byte.toString(16).padStart(2,'0').toUpperCase()).join(' ');
  return `Filetype: IR signals file\nVersion: 1\n#\nname: ${name}\ntype: parsed\nprotocol: ${protocol}\naddress: ${bytes(frame.slice(1,5))}\ncommand: ${bytes(frame.slice(5,9))}\n`;
}

export function parseIrRaw(frame){
 if(frame.length<10)throw new Error('Incomplete RAW infrared capture.');
 const view=new DataView(frame.buffer,frame.byteOffset,frame.byteLength);
 const frequency=view.getUint32(0,true),count=view.getUint16(4,true);
 if(frequency<10000||frequency>100000||count<1||count>512||frame.length!==6+count*4)throw new Error('Invalid RAW infrared capture.');
 const pulses=[];
 for(let i=0;i<count*2;i++){
  const word=view.getUint16(6+i*2,true),duration=word&0x7fff,level=word>>>15;
  if(!duration){if(i!==count*2-1)throw new Error('Zero duration inside RAW capture.');continue;}
  if(!pulses.length && !level)throw new Error('RAW capture must begin with an optical mark.');
  if(pulses.length && pulses[pulses.length-1].level===level)pulses[pulses.length-1].duration+=duration;
  else pulses.push({level,duration});
 }
 return {frequency,count,pulses,duration:pulses.reduce((sum,pulse)=>sum+pulse.duration,0)};
}
export function serializeIrRawCapture(frame,name){
 if(!/^[A-Za-z0-9_-]{1,31}$/.test(name))throw new Error('Invalid infrared capture name.');
 const capture=parseIrRaw(frame);
 if(capture.duration>900000||capture.pulses.some(pulse=>pulse.duration>32767))throw new Error('Capture exceeds native IR file timing limits; it can still be replayed directly.');
 return `Filetype: IR signals file\nVersion: 1\n#\nname: ${name}\ntype: raw\nfrequency: ${capture.frequency}\nduty_cycle: 0.330000\ndata: ${capture.pulses.map(pulse=>pulse.duration).join(' ')}\n`;
}

export function encodeIrRename(path,name){
 const match=/^\/sdcard\/ir\/([^/]+)\.ir$/i.exec(path);
 if(!match)throw new Error('Choose a signal directly in /sdcard/ir.');
 const encoder=new TextEncoder(),old=encoder.encode(match[1]),next=encoder.encode(name);
 const valid=text=>text.length>0&&!/[\/\\:*?"<>|\r\n\0]/.test(text)&&!/[. ]$/.test(text)&&! /^[. ]/.test(text);
 if(!valid(match[1])||!valid(name)||old.length>=32||next.length>=32)throw new Error('Use a valid name up to 31 UTF-8 bytes, without the .ir extension.');
 const data=new Uint8Array(2+old.length+next.length);data.set([old.length,next.length]);data.set(old,2);data.set(next,2+old.length);return data;
}
