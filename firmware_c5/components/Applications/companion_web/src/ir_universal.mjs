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

import {parseIrLibrary} from './infrared.mjs';

const INTERVAL_MS=90;
const MAX_BUTTONS=64;
export async function loadUniversal(link,path,cancelled=()=>false){
  if(!/^\/(assets|sdcard)\/ir\/(tv|audio)\.ir$/.test(path))throw new Error('Invalid universal library path.');
  const opened=await link.command(8,0x20,new TextEncoder().encode(path));
  if(opened.length!==2)throw new Error('Invalid universal remote response.');
  const total=new DataView(opened.buffer,opened.byteOffset,2).getUint16(0,true),groups=new Map();
  for(let offset=0;offset<total;){
    if(cancelled())return null;
    const result=parseIrLibrary(await link.command(8,0x21,Uint8Array.of(offset&255,offset>>8)));
    if(result.total!==total||!result.rows.length)throw new Error('Universal remote changed while loading.');
    for(const row of result.rows){
      if(row.index!==offset++)throw new Error('Invalid universal remote sequence.');
      const key=row.name.toLowerCase();
      if(!groups.has(key)){
        if(groups.size===MAX_BUTTONS)throw new Error('Too many universal buttons; use the paginated remote library.');
        groups.set(key,{name:row.name,indices:[]});
      }
      groups.get(key).indices.push(row.index);
    }
  }
  return cancelled()?null:[...groups.values()];
}
export async function sendUniversal(link,indices,{cancelled=()=>false,progress=()=>{},wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
  let sent=0;
  for(const index of indices){
    if(cancelled())break;
    if(!Number.isInteger(index)||index<0||index>65535)throw new Error('Invalid universal signal index.');
    await link.command(8,0x22,Uint8Array.of(index&255,index>>8));
    progress(++sent,indices.length);
    if(sent<indices.length&&!cancelled())await wait(INTERVAL_MS);
  }
  return {sent,cancelled:cancelled()};
}
