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

const MAX_ENTRIES=8192;
const STOP_TIMEOUT_MS=5000;
const encoder=new TextEncoder();
export async function adjacentTrack(link,path,direction,{isCurrent=()=>true,list=listPage}={}){
 if(!path?.startsWith('/sdcard/')||![-1,1].includes(direction))throw Error('Choose a microSD track first.');
 const folder=path.slice(0,path.lastIndexOf('/'));
 const current=path.slice(path.lastIndexOf('/')+1);
 let first=null,last=null,previous=null,next=null,found=false,offset=0;
 for(;;){
  if(!isCurrent())return null;
  const rows=await list(link,folder,offset);
  if(!isCurrent())return null;
  if(!rows.length)break;
  if(offset+rows.length>MAX_ENTRIES)throw Error('This folder is too large for the queue. Choose a smaller music folder.');
  offset+=rows.length;
  for(const row of rows){
   if(row.directory||row.name.startsWith('.')||! /\.(mp3|wav)$/i.test(row.name))continue;
   const item={...row,path:folder+'/'+row.name};
   if(!first)first=item;
   if(row.name===current){previous=last;found=true;}
   else if(found&&!next)next=item;
   last=item;
  }
 }
 if(!found)throw Error('The selected track is no longer in this folder. Browse music again.');
 return direction===1?(next||first):(previous||last);
}

export async function switchTrack(link,file,{isCurrent=()=>true,isSessionCurrent=()=>true,wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),now=()=>Date.now()}={}){
 if(!(file?.path?.startsWith('/sdcard/')||file?.path?.startsWith('/assets/'))||! /\.(mp3|wav)$/i.test(file.path))throw Error('Invalid music track.');
 if(!isCurrent())return false;
 await link.command(10,0x11);
 const deadline=now()+STOP_TIMEOUT_MS;
 for(;;){
  if(!isCurrent())return false;
  const status=await link.command(10,0x13);
  if(!isCurrent())return false;
  if(status.length!==18||status[0]>1||status[1]>1)throw Error('Invalid player status.');
  if(!status[0])break;
  if(now()>=deadline)throw Error('Audio is still stopping. No new track was started.');
  await wait(100);
 }
 if(!isCurrent())return false;
 await link.command(10,0x10,encoder.encode(file.path));
 if(!isCurrent()){
  if(link.connected!==false&&isSessionCurrent())await link.command(10,0x11);
  return false;
 }
 return true;
}

const LIBRARY_TRACK_LIMIT=64;
const LIBRARY_DEPTH_LIMIT=3;
const LIBRARY_PATH_BYTES=192;
export async function scanMusicLibrary(link,{isCurrent=()=>true,list=listPage,onProgress=()=>{}}={}){
 const tracks=[];let visited=0,truncated=false;const errors=[];
 const scan=async(folder,depth)=>{
  if(depth>LIBRARY_DEPTH_LIMIT||tracks.length>=LIBRARY_TRACK_LIMIT||!isCurrent())return;
  let offset=0;
  for(;;){
   if(!isCurrent()||tracks.length>=LIBRARY_TRACK_LIMIT)return;
   let rows;
   try{rows=await list(link,folder,offset);}catch(error){if(isCurrent())errors.push({path:folder,message:error.message});return;}
   if(!isCurrent()||!rows.length)return;
   if(visited+rows.length>MAX_ENTRIES){truncated=true;return;}
   visited+=rows.length;offset+=rows.length;
   onProgress({folder,count:tracks.length});
   for(const row of rows){
    if(!isCurrent()||truncated||tracks.length>=LIBRARY_TRACK_LIMIT)return;
    const path=folder+'/'+row.name;
    if(row.name.startsWith('.')||encoder.encode(path).length>=LIBRARY_PATH_BYTES)continue;
    if(row.directory)await scan(path,depth+1);
    else if(/\.(mp3|wav)$/i.test(row.name))tracks.push({...row,path});
   }
  }
 };
 for(const root of ['/sdcard','/assets']){if(truncated||!isCurrent())break;await scan(root,0);}
 return {tracks,errors,truncated:truncated||tracks.length===LIBRARY_TRACK_LIMIT,cancelled:!isCurrent()};
}
