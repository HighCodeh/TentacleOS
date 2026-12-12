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

import {listPage} from './files.mjs';
const MAX_FILES=64;
const MAX_ENTRIES=4096;
const INTERVAL_MS=180;
export async function loadBurst(link,cancelled=()=>false){
 const files=[];let offset=0,limited=false;
 while(!cancelled()){
  const rows=await listPage(link,'/sdcard/ir',offset);
  if(!rows.length)break;
  for(const row of rows){
   if(!row.directory&&!row.name.startsWith('.')&&/\.ir$/i.test(row.name)){
    if(files.length===MAX_FILES){limited=true;break;}
    files.push({name:row.name,path:'/sdcard/ir/'+row.name});
   }
  }
  offset+=rows.length;
  if(limited||offset>=MAX_ENTRIES){limited=true;break;}
 }
 files.sort((a,b)=>{const x=a.name.toLowerCase(),y=b.name.toLowerCase();return x<y?-1:x>y?1:0;});
 return {files,limited,cancelled:cancelled()};
}
export async function sendBurst(link,files,{cancelled=()=>false,progress=()=>{},wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 if(files.length>MAX_FILES)throw new Error('Too many burst files.');
 let sent=0;
 try{
  for(const file of files){
   if(cancelled())break;
   if(!/^\/sdcard\/ir\/[^/\0]+\.ir$/i.test(file.path)||file.path.includes('..'))throw new Error('Invalid burst path.');
   const data=await link.command(8,0x20,new TextEncoder().encode(file.path));
   if(data.length!==2)throw new Error('Invalid IR file response.');
   if(!new DataView(data.buffer,data.byteOffset,2).getUint16(0,true))throw new Error(`${file.name}: no signals.`);
   if(cancelled())break;
   await link.command(8,0x22,Uint8Array.of(0,0));
   progress(++sent,files.length,file.name);
   if(sent<files.length&&!cancelled())await wait(INTERVAL_MS);
  }
 }finally{await link.command(8,0x23);}
 return {sent,cancelled:cancelled()};
}
