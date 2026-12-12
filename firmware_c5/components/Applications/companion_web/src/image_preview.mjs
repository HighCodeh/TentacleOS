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

import {downloadFile} from './files.mjs';
import {coverMime,pngPreviewMime} from './video_cover.mjs';

const MAX_BYTES=4*1024*1024,MAX_PIXELS=16*1024*1024,MAX_DIMENSION=4096,MAX_FRAMES=128;
export function imagePreviewMime(bytes){
 if(!(bytes instanceof Uint8Array)||!bytes.length||bytes.length>MAX_BYTES)throw Error('Images are limited to 4 MiB.');
 if(bytes[0]===255&&bytes[1]===216)return coverMime(bytes,1);
 if(bytes[0]===137)return pngPreviewMime(bytes);
 const signature=new TextDecoder().decode(bytes.subarray(0,6));
 if(!['GIF87a','GIF89a'].includes(signature)||bytes.length<13)throw Error('Choose a JPEG, PNG or GIF image.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),width=view.getUint16(6,true),height=view.getUint16(8,true);
 if(!width||!height||width>MAX_DIMENSION||height>MAX_DIMENSION||width*height>MAX_PIXELS)throw Error('GIF dimensions exceed the preview limit.');
 let offset=13,frames=0;
 const palette=packed=>packed&128?3*(1<<((packed&7)+1)):0;
 offset+=palette(bytes[10]);
 const blocks=()=>{
  while(offset<bytes.length){const size=bytes[offset++];if(!size)return;offset+=size;}
  throw Error('Truncated GIF data.');
 };
 while(offset<bytes.length){
  const kind=bytes[offset++];
  if(kind===0x3b){if(!frames)throw Error('GIF has no image frames.');return 'image/gif';}
  if(kind===0x21){if(offset>=bytes.length)break;offset++;blocks();continue;}
  if(kind!==0x2c||offset+9>bytes.length)throw Error('Invalid GIF frame.');
  const x=view.getUint16(offset,true),y=view.getUint16(offset+2,true),w=view.getUint16(offset+4,true),h=view.getUint16(offset+6,true);
  if(!w||!h||x+w>width||y+h>height)throw Error('Invalid GIF frame dimensions.');
  if(++frames>MAX_FRAMES||width*height*frames>MAX_PIXELS)throw Error('GIF exceeds the animation preview budget. Download it instead.');
  offset+=9+palette(bytes[offset+8]);
  if(offset>=bytes.length||bytes[offset]<2||bytes[offset]>8)throw Error('Invalid GIF image data.');
  offset++;blocks();
 }
 throw Error('Truncated GIF image.');
}
export async function showImagePreview(link,file){
 if(!file||!Number.isInteger(file.size)||file.size<=0||file.size>MAX_BYTES)throw Error('Image preview supports files up to 4 MiB. Download larger files instead.');
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>Image preview</h2><p data-path class="preview-path"></p><p data-status role="status">Reading image…</p><img data-image hidden alt="Selected device image" class="image-preview-media"><div class="dialog-actions"><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector),image=$('[data-image]'),status=$('[data-status]'),button=$('[data-close]');
 $('[data-path]').textContent=file.path;
 let cancelled=false,loading=true,closed=false,url=null,finish;
 const done=new Promise(resolve=>finish=resolve);
 const release=()=>{image.onload=null;image.onerror=null;image.removeAttribute('src');if(url){URL.revokeObjectURL(url);url=null;}};
 const close=()=>{cancelled=true;release();if(loading){status.textContent='Cancelling image read…';button.disabled=true;}else dialog.close();};
 button.onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;cancelled=true;release();link.removeEventListener?.('disconnected',close);dialog.remove();if(!loading)finish();},{once:true});
 link.addEventListener?.('disconnected',close);document.body.append(dialog);dialog.showModal();
 try{
  const blob=await downloadFile(link,file.path,file.size,(read,total)=>{if(!cancelled)status.textContent=`Reading image · ${Math.floor(100*read/total)}%`;},()=>cancelled);
  const bytes=new Uint8Array(await blob.arrayBuffer());if(cancelled)return;
  const mime=imagePreviewMime(bytes);if(cancelled)return;
  url=URL.createObjectURL(new Blob([bytes],{type:mime}));
  image.onload=()=>{if(!cancelled)status.textContent=`${image.naturalWidth} × ${image.naturalHeight} · Read-only preview`;};
  image.onerror=()=>{if(!cancelled){image.hidden=true;status.textContent='The browser could not decode this image.';status.classList.add('error');release();}};
  image.hidden=false;image.src=url;status.textContent='Decoding image…';
 }catch(error){if(!cancelled){status.textContent=error.message;status.classList.add('error');}}
 finally{loading=false;if(cancelled){if(!closed)dialog.close();else finish();}else{button.disabled=false;button.textContent='Close';}}
 await done;
}
