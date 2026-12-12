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
const CANCELLED_ERROR=0x10c;
export function parseStorageFormat(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==7||bytes[0]>1||bytes[1]>100||bytes[2]>1)throw Error('Invalid SD format status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const result={pending:!!bytes[0],percent:bytes[1],cancelled:!!bytes[2],error:view.getInt32(3,true)};
 return result;
}
export async function showStorageFormat(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Format microSD</h2><p>Erase all files and create a new filesystem</p></div></div><p class="notice">ALL files, captures, scripts and settings on the microSD will be erased. Keep the card inserted. Cancellation may leave the card unreadable and require another format.</p><div class="form"><label>Filesystem<select data-mode><option value="0">Automatic (FAT32 / exFAT)</option><option value="1">exFAT</option></select></label><label>Type FORMAT to confirm<input data-confirm autocomplete="off" spellcheck="false"></label></div><progress data-progress max="100" value="0"></progress><p data-status role="status">Waiting for confirmation</p><div class="dialog-actions"><button data-start>Erase & format</button><button data-cancel disabled>Cancel format</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 let running=false,needsStop=false,stopRequested=false,closeWanted=false,closed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(closed)return;$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const disconnected=()=>{closed=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!running)finish();},{once:true});
 const poll=async ticket=>{
  for(;;){
   if(closed)return;
   const bytes=await link.command(0,stopRequested?0x7e:0x7d,stopRequested?new Uint8Array():ticket);
   if(closed)return;
   const state=parseStorageFormat(bytes);$('[data-progress]').value=state.percent;
   if(!state.pending){
    needsStop=false;
    if(state.error){if(state.cancelled&&state.error===CANCELLED_ERROR)message('Formatting cancelled; the card may need formatting again.');else message('SD format failed (0x'+(state.error>>>0).toString(16)+').',true);}
    else if(state.percent===100)message('microSD formatted and mounted. All previous files were erased.');
    else message('No format is running.');
    return;
   }
   message(stopRequested?'Cancelling · waiting for filesystem cleanup…':'Formatting · '+state.percent+'%');
   await wait(POLL_MS);
  }
 };
 const perform=async start=>{
  if(running||closed)return;
  if(start&&$('[data-confirm]').value!=='FORMAT'){message('Type FORMAT to confirm erasing all microSD files.',true);return;}
  running=true;$('[data-mode]').disabled=true;$('[data-confirm]').disabled=true;$('[data-start]').disabled=true;$('[data-cancel]').disabled=false;
  try{
   let ticket;
   if(start){
    needsStop=true;stopRequested=false;closeWanted=false;$('[data-progress]').value=0;message('Starting format…');
    ticket=await link.command(0,0x7c,Uint8Array.of(Number($('[data-mode]').value)));
    if(closed)return;
    if(ticket.length!==4||new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true)===0)throw Error('Invalid SD format ticket.');
   }else stopRequested=true;
   await poll(ticket);
  }catch(error){message(error.message+' · Use Cancel to retry cleanup.',true);}
  finally{
   running=false;
   if(closed){finish();return;}
   if(closeWanted&&!needsStop){dialog.close();return;}
   $('[data-start]').disabled=needsStop;$('[data-mode]').disabled=needsStop;$('[data-confirm]').disabled=needsStop;if(!needsStop)$('[data-confirm]').value='';$('[data-cancel]').disabled=!needsStop;$('[data-cancel]').textContent=needsStop?'Retry cleanup':'Cancel format';$('[data-close]').disabled=false;
  }
 };
 $('[data-start]').onclick=()=>perform(true);
 $('[data-cancel]').onclick=()=>{stopRequested=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!needsStop&&!running){dialog.close();return;}stopRequested=true;message('Cancelling before closing…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;
 dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();await done;
}
