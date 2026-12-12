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

import {downloadRange} from './files.mjs';

const MAX_COVER_BYTES=4*1024*1024;
const MAX_DIMENSION=4096;
const MAX_PIXELS=16*1024*1024;
export function parseCoverInfo(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==9||bytes[0]>2)throw Error('Invalid cover information.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const format=bytes[0],offset=view.getUint32(1,true),size=view.getUint32(5,true);
 if(!format){if(offset||size)throw Error('Invalid empty cover.');return null;}
 if(!offset||!size||offset+size>0xffffffff)throw Error('Invalid cover range.');
 if(size>MAX_COVER_BYTES)throw Error('Cover exceeds the 4 MiB preview limit.');
 return {format,offset,size};
}
export function coverMime(bytes,format){
 if(!(bytes instanceof Uint8Array)||bytes.length>MAX_COVER_BYTES)throw Error('Invalid cover image.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 let width=0,height=0;
 if(format===2){
  const signature=[137,80,78,71,13,10,26,10];
  if(bytes.length<33||!signature.every((b,i)=>bytes[i]===b)||view.getUint32(8)!==13||view.getUint32(12)!==0x49484452)throw Error('Invalid PNG cover.');
  width=view.getUint32(16);height=view.getUint32(20);
 }else if(format===1){
  if(bytes.length<4||bytes[0]!==255||bytes[1]!==216)throw Error('Invalid JPEG cover.');
  let offset=2;
  while(offset<bytes.length){
   if(bytes[offset++]!==255)throw Error('Invalid JPEG marker.');
   while(offset<bytes.length&&bytes[offset]===255)offset++;
   if(offset>=bytes.length)break;
   const marker=bytes[offset++];
   if(marker===0xda||marker===0xd9)break;
   if(marker===0x01||(marker>=0xd0&&marker<=0xd7))continue;
   if(offset+2>bytes.length)break;
   const length=view.getUint16(offset);
   if(length<2||length>bytes.length-offset)throw Error('Invalid JPEG segment.');
   if([0xc0,0xc1,0xc2].includes(marker)){
    if(length<8)throw Error('Invalid JPEG dimensions.');
    height=view.getUint16(offset+3);width=view.getUint16(offset+5);break;
   }
   offset+=length;
  }
 }else throw Error('Unsupported cover format.');
 if(!width||!height||width>MAX_DIMENSION||height>MAX_DIMENSION||width*height>MAX_PIXELS)throw Error('Cover dimensions exceed the preview limit or are invalid.');
 return format===1?'image/jpeg':'image/png';
}
export function pngPreviewMime(bytes){
 const mime=coverMime(bytes,2),view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 let offset=8;
 while(offset+12<=bytes.length){
  const size=view.getUint32(offset),type=view.getUint32(offset+4);
  if(size>bytes.length-offset-12)throw Error('Truncated PNG image.');
  if(type===0x6163544c)throw Error('Animated PNG is not supported. Use GIF or download the file.');
  offset+=size+12;
  if(type===0x49454e44)return mime;
 }
 throw Error('Truncated PNG image.');
}
export async function loadVideoCover(link,path,{progress=()=>{},isCancelled=()=>false}={}){
 if(isCancelled())throw Error('Cover cancelled.');
 const bytes=await link.command(10,0x16,new TextEncoder().encode(path));
 if(isCancelled())throw Error('Cover cancelled.');
 const info=parseCoverInfo(bytes);if(!info)return null;
 const blob=await downloadRange(link,path,info,{progress,isCancelled});
 const image=new Uint8Array(await blob.arrayBuffer());
 if(isCancelled())throw Error('Cover cancelled.');
 return new Blob([image],{type:info.format===2?pngPreviewMime(image):coverMime(image,info.format)});
}
