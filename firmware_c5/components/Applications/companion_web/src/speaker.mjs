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

const POLL_MS=250;
export function parseSpeakerStatus(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==12||bytes[0]>1||bytes[1]>1)throw Error('Invalid speaker status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const result={pending:!!bytes[0],cancelled:!!bytes[1],error:view.getInt32(2,true),note:view.getUint16(6,true),count:view.getUint16(8,true),frequency:view.getUint16(10,true)};
 if(result.note>result.count||result.count>64)throw Error('Invalid speaker progress.');return result;
}
export function parseSpeakerCatalog(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length<34||!bytes[0]||bytes[0]>16||bytes.length!==34+bytes[1]*38)throw Error('Invalid speaker catalog.');
 const text=offset=>{const field=bytes.subarray(offset,offset+32),end=field.indexOf(0);if(end<1)throw Error('Invalid melody name.');return new TextDecoder().decode(field.subarray(0,end));};
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),songs=[];
 for(let index=0;index<bytes[1];index++){const offset=34+38*index,count=view.getUint16(offset+32,true),duration=view.getUint32(offset+34,true);if(!count||count>64||!duration)throw Error('Invalid melody details.');songs.push({name:text(offset),count,duration});}
 return {categories:bytes[0],name:text(2),songs};
}
export async function showSpeaker(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Speaker test</h2><p>Native Highboy melody library</p></div></div><div class="form"><label>Category<select data-category disabled></select></label><label>Melody<select data-song disabled></select></label></div><dl class="details"><div><dt>Melody</dt><dd data-detail>—</dd></div><div><dt>Current note</dt><dd data-note>—</dd></div></dl><progress data-progress max="100" value="0"></progress><p data-status role="status">Loading melodies…</p><p class="hint">Plays through the Highboy speaker at the saved volume. Stop waits for the current note to finish.</p><div class="dialog-actions"><button data-start disabled>Play melody</button><button data-cancel disabled>Stop</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 const categories=[];
 let running=false,needsStop=false,stopRequested=false,closeWanted=false,closed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(closed)return;$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const disconnected=()=>{closed=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!running)finish();},{once:true});
 const poll=async ticket=>{
  for(;;){
   if(closed)return;
   const bytes=await link.command(10,stopRequested?0x23:0x22,stopRequested?new Uint8Array():ticket);
   if(closed)return;
   const state=parseSpeakerStatus(bytes);$('[data-progress]').value=state.count?100*state.note/state.count:0;$('[data-note]').textContent=`${state.note} / ${state.count} · ${state.frequency} Hz`;
   if(!state.pending){
    needsStop=false;
    if(state.error)message('Speaker failed (0x'+(state.error>>>0).toString(16)+').',true);
    else if(state.cancelled)message('Playback stopped.');
    else if(state.count&&state.note===state.count)message('Playback completed.');
    else message('No melody is playing.');
    return;
   }
   message(stopRequested?'Stopping after the current note…':`Playing note ${state.note+1} of ${state.count}`);
   await wait(POLL_MS);
  }
 };
 const perform=async start=>{
  if(running||closed)return;running=true;$('[data-category]').disabled=true;$('[data-song]').disabled=true;$('[data-start]').disabled=true;$('[data-cancel]').disabled=false;
  try{
   let ticket;
   if(start){
    needsStop=true;stopRequested=false;closeWanted=false;$('[data-progress]').value=0;message('Starting melody…');
    ticket=await link.command(10,0x21,Uint8Array.of(Number($('[data-category]').value),Number($('[data-song]').value)));
    if(closed)return;
    if(ticket.length!==4||new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true)===0)throw Error('Invalid speaker ticket.');
   }else stopRequested=true;
   await poll(ticket);
  }catch(error){message(error.message+' · Use Cancel to retry cleanup.',true);}
  finally{
   running=false;
   if(closed){finish();return;}
   if(closeWanted&&!needsStop){dialog.close();return;}
   $('[data-category]').disabled=needsStop;$('[data-song]').disabled=needsStop;$('[data-start]').disabled=needsStop;$('[data-cancel]').disabled=!needsStop;$('[data-cancel]').textContent=needsStop?'Retry cleanup':'Stop';$('[data-close]').disabled=false;
  }
 };
 $('[data-start]').onclick=()=>perform(true);
 $('[data-cancel]').onclick=()=>{stopRequested=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!needsStop&&!running){dialog.close();return;}stopRequested=true;message('Cancelling before closing…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;
 dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 const selectSongs=()=>{const category=categories[Number($('[data-category]').value)];$('[data-song]').replaceChildren();category.songs.forEach((song,index)=>{const option=document.createElement('option');option.value=index;option.textContent=song.name;$('[data-song]').append(option);});$('[data-song]').value='0';describe();};
 const describe=()=>{const song=categories[Number($('[data-category]').value)]?.songs[Number($('[data-song]').value)];$('[data-detail]').textContent=song?`${song.count} notes · ${(song.duration/1000).toFixed(1)} s`:'No melodies';$('[data-start]').disabled=!song;};
 $('[data-category]').onchange=selectSongs;$('[data-song]').onchange=describe;
 document.body.append(dialog);dialog.showModal();running=true;
 try{
  let total=1;
  for(let index=0;index<total;index++){
   const bytes=await link.command(10,0x20,Uint8Array.of(index));if(closed||closeWanted)break;
   const category=parseSpeakerCatalog(bytes);if(index&&category.categories!==total)throw Error('Speaker catalog changed.');total=category.categories;categories.push(category);
  }
  if(!closed&&!closeWanted){categories.forEach((category,index)=>{const option=document.createElement('option');option.value=index;option.textContent=category.name;$('[data-category]').append(option);});$('[data-category]').value='0';selectSongs();$('[data-category]').disabled=false;$('[data-song]').disabled=false;message('Choose a melody to test the speaker.');}
 }catch(error){message(error.message,true);}
 finally{running=false;if(closed)finish();else if(closeWanted)dialog.close();}
 await done;
}
