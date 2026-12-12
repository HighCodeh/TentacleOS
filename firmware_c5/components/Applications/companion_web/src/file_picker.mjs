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

import { listPageInfo } from './files.mjs';

// All tool workflows share this bounded, paginated device-file picker.
export function pickFile(link, {title='Choose a file', root='/sdcard', extensions=[], sources=[], unavailable=()=>''}={}) {
  return new Promise(resolve => {
    const dialog=document.createElement('dialog');dialog.className='editor-dialog file-picker';
    dialog.innerHTML='<header class="picker-head"><h2></h2><button type="button" aria-label="Close file picker">✕</button></header><label class="picker-source" hidden>Source<select aria-label="File source"></select></label><p class="picker-path"></p><div class="toolbar"><button data-up>↑ Parent</button><button data-prev>← Previous</button><button data-next>Next →</button><button data-retry hidden>Try again</button></div><div class="picker-items"></div><p class="picker-status" role="status"></p>';
    dialog.querySelector('h2').textContent=title;
    const sourceSelect=dialog.querySelector('.picker-source select');
    if(sources.length){
      dialog.querySelector('.picker-source').hidden=false;
      for(const source of sources){const option=document.createElement('option');option.value=source.root;option.textContent=source.label;sourceSelect.append(option);}
      if(!sources.some(source=>source.root===root))root=sources[0].root;
      sourceSelect.value=root;
    }
    let folder=root,offset=0,history=[],loading=false,selection=null,closed=false;
    sourceSelect.onchange=()=>{if(loading||closed)return;root=sourceSelect.value;folder=root;offset=0;history=[];void load();};
    const finish=value=>{if(closed)return;selection=value;dialog.close();};
    const disconnected=()=>finish(null);
    link.addEventListener?.('disconnected',disconnected);
    dialog.querySelector('header button').onclick=()=>finish(null);
    dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!loading)resolve(selection);});
    async function load(){
      if(loading||closed)return;loading=true;
      const status=dialog.querySelector('.picker-status');status.textContent='Reading device files…';sourceSelect.disabled=true;dialog.querySelector('[data-retry]').hidden=true;
      dialog.querySelector('.picker-path').textContent=folder;
      dialog.querySelector('.picker-items').replaceChildren();
      for(const button of dialog.querySelectorAll('.toolbar button'))button.disabled=true;
      try{
        const {entries:rows,hasMore}=await listPageInfo(link,folder,offset);if(closed)return;
        dialog.querySelector('.picker-path').textContent=folder;
        const items=dialog.querySelector('.picker-items');items.replaceChildren();
        for(const entry of rows){
          if(!entry.directory&&extensions.length&&!extensions.some(ext=>entry.name.toLowerCase().endsWith(ext)))continue;
          const button=document.createElement('button');button.className='picker-entry';
          const name=document.createElement('span'),meta=document.createElement('small');
          name.textContent=(entry.directory?'▸ ':'')+entry.name;
          const candidate={...entry,path:folder.replace(/\/$/,'')+'/'+entry.name};
          const reason=unavailable(candidate);
          meta.textContent=reason||(entry.directory?'Folder':`${(entry.size/1024).toFixed(1)} KiB`);
          button.disabled=!!reason;if(reason)button.title=reason;
          button.append(name,meta);items.append(button);
          button.onclick=()=>{if(loading||closed||button.disabled)return;const path=folder.replace(/\/$/,'')+'/'+entry.name;
            if(entry.directory){folder=path;offset=0;history=[];void load();}
            else finish({...entry,path});};
        }
        status.textContent=items.childElementCount?'Select a file to continue.':'No matching files on this page.';
        dialog.querySelector('[data-up]').disabled=folder===root;
        dialog.querySelector('[data-prev]').disabled=!history.length;
        dialog.querySelector('[data-next]').disabled=!hasMore;
        dialog.querySelector('[data-next]').onclick=()=>{if(loading||closed||!hasMore)return;history.push(offset);offset+=rows.length;void load();};
      }catch(error){
        if(!closed){status.textContent=error.message;dialog.querySelector('[data-up]').disabled=folder===root;dialog.querySelector('[data-prev]').disabled=!history.length;const retry=dialog.querySelector('[data-retry]');retry.hidden=false;retry.disabled=false;}
      }
      finally{loading=false;if(closed)resolve(selection);else sourceSelect.disabled=false;}
    }
    dialog.querySelector('[data-up]').onclick=()=>{if(loading||closed||folder===root)return;folder=folder.slice(0,folder.lastIndexOf('/'));offset=0;history=[];void load();};
    dialog.querySelector('[data-prev]').onclick=()=>{if(loading||closed||!history.length)return;offset=history.pop()??0;void load();};
    dialog.querySelector('[data-retry]').onclick=()=>{if(!loading&&!closed)void load();};
    document.body.append(dialog);dialog.showModal();void load();
  });
}
