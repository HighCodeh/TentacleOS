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

export function showStorageEject(link){return showStorageAction(link,false);}
export function showStorageRemount(link){return showStorageAction(link,true);}
async function showStorageAction(link,isRemount){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Eject microSD</h2><p>Finish using the card before removing it</p></div></div><p>Open files or an active storage operation may prevent ejection. Ejecting does not erase files. Reinsert the card to mount it again.</p><p data-status role="status">Ready to request safe ejection.</p><div class="dialog-actions"><button data-eject>Eject microSD</button><button data-close>Cancel</button></div>';
 const $=selector=>dialog.querySelector(selector);
 if(isRemount){dialog.querySelector('h2').textContent='Remount microSD';dialog.querySelector('.panel-head p').textContent='Reopen the card filesystem';dialog.querySelector('.panel-head + p').textContent='This closes and reopens the microSD mount without formatting it. Open files and active storage operations prevent remounting. Files and captures are preserved.';$('[data-status]').textContent='Ready to request remount.';$('[data-eject]').textContent='Remount microSD';}
 let pending=false,closing=false,closed=false,attempted=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const close=()=>{closing=true;if(!pending)dialog.close();else{$('[data-status]').textContent='Waiting for storage result…';$('[data-close]').disabled=true;}};
 const disconnected=()=>{closing=true;dialog.close();};link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{closed=true;closing=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!pending)finish();},{once:true});
 $('[data-close]').onclick=close;
 $('[data-eject]').onclick=async()=>{
  if(pending||closing||attempted)return;pending=true;attempted=true;$('[data-eject]').disabled=true;$('[data-status]').textContent=isRemount?'Remounting microSD…':'Ejecting microSD…';
  try{
   const response=await link.command(0,isRemount?0x7b:0x7a,Uint8Array.of(1));if(closing)return;
   if(!(response instanceof Uint8Array)||response.length!==4)throw Error('Invalid storage response. Check storage status before further action.');
   const error=new DataView(response.buffer,response.byteOffset,4).getInt32(0,true);
   if(error)throw Error(`${isRemount?'Remount':'Ejection'} failed (0x${(error>>>0).toString(16)}). Close files and storage operations, then check the card status.`);
   $('[data-status]').textContent=isRemount?'microSD remounted. Files are available again.':'microSD ejected. You can remove the card.';
  }catch(error){if(!closing){$('[data-status]').textContent=error.message;$('[data-status]').classList.add('error');}}
  finally{pending=false;if(closing){if(!closed)dialog.close();else finish();}else $('[data-close]').textContent='Close';}
 };
 document.body.append(dialog);dialog.showModal();await done;
}
