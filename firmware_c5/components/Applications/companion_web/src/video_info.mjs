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

import {loadVideoCover} from './video_cover.mjs';

const VIDEO_INFO_BYTES=210;
const SECONDS_PER_MINUTE=60,SECONDS_PER_HOUR=3600;
function formatDuration(seconds){
 if(!seconds)return 'Unknown';
 const minutes=Math.floor(seconds/SECONDS_PER_MINUTE),tail=String(seconds%SECONDS_PER_MINUTE).padStart(2,'0');
 return seconds<SECONDS_PER_HOUR?minutes+':'+tail:Math.floor(seconds/SECONDS_PER_HOUR)+':'+String(minutes%SECONDS_PER_MINUTE).padStart(2,'0')+':'+tail;
}
const CODECS=['No video track','H.264','MJPEG','MPEG-4','Other video'];
export function parseVideoInfo(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==VIDEO_INFO_BYTES)throw Error('Invalid video information.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const string=(start,length)=>{const field=bytes.subarray(start,start+length),end=field.indexOf(0);if(end<0)throw Error('Invalid video text field.');return new TextDecoder().decode(field.subarray(0,end));};
 if(bytes[208]>=CODECS.length||bytes[209]>1)throw Error('Invalid video track information.');
 return {title:string(0,64),artist:string(64,64),album:string(128,64),year:string(192,8),seconds:view.getUint32(200,true),width:view.getUint16(204,true),height:view.getUint16(206,true),codec:CODECS[bytes[208]],audio:!!bytes[209]};
}
export async function showVideoInfo(link,file){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Video information</h2><p data-path class="muted"></p></div></div><dl data-fields class="details"></dl><figure data-cover hidden><img data-image alt="Embedded video cover" class="video-cover-media"></figure><button data-load-cover disabled>Load cover</button><p class="notice">Metadata inspection, as on the Highboy screen. Video playback is unavailable.</p><p data-status role="status">Reading video information…</p><div class="dialog-actions"><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-path]').textContent=file.path;
 let cancelled=false,loading=true,closed=false,coverURL=null,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{cancelled=true;if(loading){$('[data-status]').textContent='Finishing metadata read…';$('[data-close]').disabled=true;}else dialog.close();};
 const disconnected=()=>{cancelled=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;cancelled=true;link.removeEventListener?.('disconnected',disconnected);if(coverURL){URL.revokeObjectURL(coverURL);coverURL=null;}$('[data-image]').onerror=null;$('[data-image]').onload=null;$('[data-image]').src='';dialog.remove();if(!loading)finish();},{once:true});
 $('[data-load-cover]').onclick=async()=>{
  if(loading||cancelled)return;
  loading=true;$('[data-load-cover]').disabled=true;$('[data-status]').classList.remove('error');$('[data-status]').textContent='Reading cover…';
  try{
   const blob=await loadVideoCover(link,file.path,{isCancelled:()=>cancelled,progress:(read,total)=>{$('[data-status]').textContent='Reading cover · '+Math.floor(100*read/total)+'%';}});
   if(cancelled)return;
   if(!blob){$('[data-status]').textContent='No embedded cover in this file.';return;}
   if(coverURL)URL.revokeObjectURL(coverURL);
   coverURL=URL.createObjectURL(blob);
   const image=$('[data-image]');
   image.onload=()=>{if(!cancelled)$('[data-status]').textContent='Embedded cover loaded.';};
   image.onerror=()=>{if(!cancelled){$('[data-cover]').hidden=true;$('[data-status]').textContent='The browser could not decode this cover.';$('[data-status]').classList.add('error');if(coverURL){URL.revokeObjectURL(coverURL);coverURL=null;}}};
   image.src=coverURL;$('[data-cover]').hidden=false;
  }catch(error){if(!cancelled){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{loading=false;if(cancelled){if(!closed)dialog.close();else finish();}else{$('[data-load-cover]').disabled=false;$('[data-close]').disabled=false;}}
 };
 document.body.append(dialog);dialog.showModal();
 try{
  const bytes=await link.command(10,0x15,new TextEncoder().encode(file.path));
  if(cancelled)return;
  const data=parseVideoInfo(bytes),duration=formatDuration(data.seconds);
  for(const [name,value] of [['Title',data.title||file.name],['Artist',data.artist||'—'],['Album',data.album||'—'],['Year',data.year||'—'],['Duration',duration],['Resolution',data.width&&data.height?data.width+' × '+data.height:'Unknown'],['Codec',data.codec],['Audio track',data.audio?'Present':'Not reported']]){
   const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);
  }
  $('[data-status]').textContent=file.path.startsWith('/assets/')?'Information read from internal assets':'Information read from microSD';$('[data-load-cover]').disabled=false;
 }catch(error){if(!cancelled){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
 finally{loading=false;if(cancelled){if(!closed)dialog.close();else finish();}else{$('[data-close]').disabled=false;$('[data-close]').textContent='Close';}}
 await done;
}
