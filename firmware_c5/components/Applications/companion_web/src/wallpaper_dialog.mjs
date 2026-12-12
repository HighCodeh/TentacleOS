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


import {WallpaperSession,wallpaperExtensions} from './wallpaper.mjs';
import {pickFile} from './file_picker.mjs';
export async function showWallpaper(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog wallpaper-dialog';dialog.innerHTML=`<div class="panel-head"><div><h2>Home wallpaper</h2><p class="muted">Theme, Octobit or media from microSD</p></div></div><form class="form"><fieldset data-fields disabled><label>Background<select data-kind><option value="0">Theme background</option><option value="1">Octobit mascot</option><option value="2">File from microSD</option></select></label><label>Selected file<input data-file readonly placeholder="Choose a wallpaper"></label><button data-browse type="button">Browse wallpapers</button><label>Image fit<select data-fit><option value="0">Fill screen · crop edges</option><option value="1">Fit inside · preserve whole image</option></select></label><label>Darken (%)<input data-dim type="number" min="0" max="80" step="1"></label><label class="check"><input data-motion type="checkbox"> Animate GIF / video loops</label><button type="submit" class="primary">Validate and save</button></fieldset></form><p class="notice">PNG/JPEG/GIF: up to 2 MiB; HWP: up to 60 seconds. Highboy checks decoder and memory limits before saving. The Companion screen stays locked; Home shows the wallpaper after you exit.</p><p data-status role="status">Reading preferences…</p><div class="dialog-actions"><button data-retry hidden>Retry reading preferences</button><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector);let session=new WallpaperSession(link),busy=false,closing=false,disposed=false,loaded=false,reading=false,timer,finish;
 const done=new Promise(resolve=>finish=resolve),status=$('[data-status]');
 const controls=()=>{$('[data-retry]').hidden=loaded||reading;$('[data-retry]').disabled=reading||busy||closing;$('[data-fields]').disabled=busy||closing||!loaded;$('[data-browse]').disabled=busy||closing||$('[data-kind]').value!=='2';$('[data-close]').disabled=closing;};
 const error=err=>{if(disposed||closing)return;status.textContent=err.message;status.classList.add('error');controls();};
 const refresh=async()=>{const config=await session.get();if(disposed||closing)return;$('[data-kind]').value=String(config.kind);$('[data-fit]').value=String(config.fit);$('[data-dim]').value=String(config.dim);$('[data-motion]').checked=config.motion;$('[data-file]').value=config.path;loaded=true;controls();};
 const loadPreferences=async()=>{if(reading||busy||closing||disposed||loaded)return;reading=true;controls();status.textContent='Reading preferences…';status.classList.remove('error');try{await refresh();if(!disposed&&!closing)status.textContent='Choose a background and save.';}catch(err){error(err);}finally{reading=false;if(!disposed&&!closing)controls();}};
 $('[data-retry]').onclick=()=>void loadPreferences();
 const release=async()=>{if(closing||disposed)return;closing=true;clearTimeout(timer);controls();status.textContent='Closing wallpaper validation…';try{if(link.connected)await session.close();if(!disposed)dialog.close();}catch(err){closing=false;error(err);}};
 const poll=async()=>{if(disposed||closing)return;try{const result=await session.status();if(disposed||closing)return;if(result.pending){timer=setTimeout(()=>void poll(),250);return;}await session.close();if(disposed||closing)return;session.dispose();session=new WallpaperSession(link);busy=false;if(result.error!==0)throw new Error('Wallpaper was not saved: 0x'+(result.error>>>0).toString(16));await refresh();if(!disposed&&!closing){status.textContent='Wallpaper validated and saved.';status.classList.remove('error');controls();}}catch(err){if(!disposed&&!closing){busy=session.attempted;error(err);if(busy)status.textContent+=' Close to release validation before retrying.';}}};
 $('[data-kind]').onchange=controls;$('[data-browse]').onclick=async()=>{if(busy||closing)return;busy=true;controls();try{const file=await pickFile(link,{title:'Choose wallpaper',root:'/sdcard/wallpapers',extensions:wallpaperExtensions});if(file&&!disposed&&!closing)$('[data-file]').value=file.path;}catch(err){error(err);}finally{busy=false;if(!disposed)controls();}};
 $('form').onsubmit=event=>{event.preventDefault();if(busy||closing||!loaded)return;busy=true;controls();status.textContent='Validating media on Highboy…';const kind=Number($('[data-kind]').value);try{const request=session.start({kind,fit:Number($('[data-fit]').value),dim:Number($('[data-dim]').value),motion:$('[data-motion]').checked,path:kind===2?$('[data-file]').value:''});request.then(()=>{if(!disposed&&!closing)void poll();}).catch(error);}catch(err){busy=false;error(err);}};
 $('[data-close]').onclick=()=>void release();dialog.addEventListener('cancel',event=>{event.preventDefault();void release();});const lost=()=>dialog.close();link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;session.dispose();clearTimeout(timer);link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});document.body.append(dialog);dialog.showModal();await loadPreferences();await done;
}
