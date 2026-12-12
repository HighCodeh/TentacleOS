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
const CANCELLED_ERROR=0x103;
export function parseStorageTest(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==15||bytes[0]>1||bytes[1]>100||bytes[2]>1)throw Error('Invalid SD test status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const result={pending:!!bytes[0],percent:bytes[1],cancelled:!!bytes[2],error:view.getInt32(3,true),read:view.getFloat32(7,true),write:view.getFloat32(11,true)};
 if(!Number.isFinite(result.read)||!Number.isFinite(result.write)||result.read<0||result.write<0)throw Error('Invalid SD test throughput.');
 return result;
}
export async function showStorageTest(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>microSD read/write test</h2><p>Native Highboy test · 1 MiB of verified data</p></div></div><dl class="details"><div><dt>Read</dt><dd data-read>—</dd></div><div><dt>Write</dt><dd data-write>—</dd></div></dl><progress data-progress max="100" value="0"></progress><p data-status role="status">Ready to test</p><p class="notice">Keep the card inserted. The test synchronizes writes, verifies the data and removes its own temporary file. Results are card/filesystem throughput, not USB transfer speed.</p><div class="dialog-actions"><button data-start class="primary">Start test</button><button data-cancel disabled>Cancel test</button><button data-close>Close</button></div>';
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
   const bytes=await link.command(0,stopRequested?0x77:0x76,stopRequested?new Uint8Array():ticket);
   if(closed)return;
   const state=parseStorageTest(bytes);$('[data-progress]').value=state.percent;
   if(!state.pending){
    needsStop=false;
    if(state.error){if(state.cancelled&&state.error===CANCELLED_ERROR)message('Test cancelled; cleanup completed.');else message('SD test failed (0x'+(state.error>>>0).toString(16)+').',true);}
    else if(state.percent===100){$('[data-read]').textContent=state.read.toFixed(2)+' MB/s';$('[data-write]').textContent=state.write.toFixed(2)+' MB/s';message('Read/write verification and cleanup completed.');}
    else message('No SD test is running.');
    return;
   }
   message(stopRequested?'Cancelling · waiting for file cleanup…':(state.percent<50?'Writing and synchronizing':'Reading and verifying')+' · '+state.percent+'%');
   await wait(POLL_MS);
  }
 };
 const perform=async start=>{
  if(running||closed)return;running=true;$('[data-start]').disabled=true;$('[data-cancel]').disabled=false;
  try{
   let ticket;
   if(start){
    needsStop=true;stopRequested=false;closeWanted=false;$('[data-progress]').value=0;$('[data-read]').textContent=$('[data-write]').textContent='—';message('Starting SD test…');
    ticket=await link.command(0,0x75);
    if(closed)return;
    if(ticket.length!==4||new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true)===0)throw Error('Invalid SD test ticket.');
   }else stopRequested=true;
   await poll(ticket);
  }catch(error){message(error.message+' · Use Cancel to retry cleanup.',true);}
  finally{
   running=false;
   if(closed){finish();return;}
   if(closeWanted&&!needsStop){dialog.close();return;}
   $('[data-start]').disabled=needsStop;$('[data-cancel]').disabled=!needsStop;$('[data-cancel]').textContent=needsStop?'Retry cleanup':'Cancel test';$('[data-close]').disabled=false;
  }
 };
 $('[data-start]').onclick=()=>perform(true);
 $('[data-cancel]').onclick=()=>{stopRequested=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!needsStop&&!running){dialog.close();return;}stopRequested=true;message('Cancelling before closing…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;
 dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();await done;
}
