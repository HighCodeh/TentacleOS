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

import {scanMusicLibrary} from './player_queue.mjs';
export async function pickMusicLibrary(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog file-picker';
 dialog.innerHTML='<div class="panel-head"><div><h2>Music library</h2><p class="muted">microSD and built-in tracks · up to 64 tracks, three subfolder levels</p></div></div><div data-items class="picker-items"></div><p data-status role="status">Scanning music…</p><div class="dialog-actions"><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector);let closed=false,pending=true,selection=null,finish;
 const done=new Promise(resolve=>finish=resolve);
 const disconnected=()=>dialog.close();
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish(selection);},{once:true});
 $('[data-close]').onclick=()=>dialog.close();
 document.body.append(dialog);dialog.showModal();
 try{
  const library=await scanMusicLibrary(link,{isCurrent:()=>!closed&&link.connected,onProgress:({folder,count})=>{if(!closed)$('[data-status]').textContent=`Scanning ${folder} · ${count} tracks`;}});
  if(!closed){
   for(const file of library.tracks){
    const button=document.createElement('button');button.className='picker-entry';
    const title=document.createElement('span'),path=document.createElement('small');title.textContent=file.name;path.textContent=file.path.slice(0,file.path.lastIndexOf('/'));button.append(title,path);
    button.onclick=()=>{if(closed)return;selection={file,tracks:library.tracks};dialog.close();};$('[data-items]').append(button);
   }
   $('[data-status]').textContent=`${library.tracks.length} tracks${library.truncated?' · scan limit reached':''}${library.errors.length?' · some folders could not be read: '+library.errors.map(error=>error.path).join(', '):''}`;
   $('[data-close]').textContent='Close';
  }
 }catch(error){if(!closed)$('[data-status]').textContent=error.message;}
 finally{pending=false;if(closed)finish(selection);}
 return done;
}
