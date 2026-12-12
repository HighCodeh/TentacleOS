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

const c5Actions={
 sync:{id:4,title:'Synchronize C5 link?',button:'End session & synchronize',description:'Companion will disconnect and release its tools before Highboy synchronizes the SPI link. The result appears on the Highboy C5 status screen.'},
 reboot:{id:5,title:'Restart C5?',button:'End session & restart C5',description:'The C5 hosts this WebUI. Companion will close before Highboy reboots the co-processor and checks its SPI link. Wi-Fi and Bluetooth will disconnect; reopen Companion on Highboy to reconnect.'},
 download:{id:6,title:'Enter C5 ROM bootloader?',button:'End session & enter ROM boot',description:'Companion will close before Highboy puts C5 in ROM download mode. Wi-Fi, Bluetooth and this WebUI stop. Flash through the C5 USB serial port, then reset the board to leave forced ROM boot. The result appears on Highboy.'},
 update:{id:8,title:'Install C5 firmware from microSD?',button:'End session & update C5',description:'Highboy will install /sdcard/c5/TentacleOS_C5.bin. Companion closes first because C5 hosts this WebUI. Progress and the result appear on Highboy. Keep power connected and do not remove the microSD. Once flashing starts, closing a screen does not cancel it.'},
 console:{id:7,title:'Open the C5 log console?',button:'End session & open C5 logs',description:'Companion will close and Highboy will show C5 logs received over SPI on its own screen. This viewer does not accept commands and is not a terminal inside this web page.'}
};
export function showC5Maintenance(link,action){
 if(!Object.hasOwn(c5Actions,action))return Promise.reject(Error('Unknown C5 maintenance action.'));
 return showRestart(link,false,false,c5Actions[action]);
}
export function showDeepSleep(link){return showRestart(link,true);}
export function showPowerOff(link){return showRestart(link,false,true);}
export async function showRestart(link,isDeepSleep=false,isPowerOff=false,c5Action=null){
 const action=c5Action?c5Action.id:isPowerOff?3:isDeepSleep?2:1,actionName=c5Action?'C5 maintenance':isPowerOff?'Power off':isDeepSleep?'Deep sleep':'Restart';
 const dialog=document.createElement('dialog');dialog.className='editor-dialog restart-dialog';
 dialog.innerHTML=`<h2>${c5Action?c5Action.title:isPowerOff?'Power off Highboy?':isDeepSleep?'Put Highboy to sleep?':'Restart Highboy?'}</h2><p>${c5Action?c5Action.description:isPowerOff?'Companion will disconnect and stop its tools before the native shutdown routine runs. Highboy flushes and unmounts the microSD. With external USB power, it may remain on its shutdown screen until you unplug the cable. Any shutdown error is shown on Highboy.':isDeepSleep?'Companion will disconnect and stop its tools, then Highboy will open its native deep sleep screen. Unplug USB and stop other radios/apps. Any remaining blocker is shown on Highboy; BACK cancels or wakes the device.':'The Companion session will end. Remote tools will stop before the P4 restarts. Open Companion on Highboy again to reconnect.'}</p><p data-status role="status">No action requested.</p><div class="dialog-actions"><button data-restart>${c5Action?c5Action.button:isPowerOff?'End session & power off':isDeepSleep?'End session & sleep':'Restart P4'}</button><button data-close>Cancel</button></div>`;
 const $=selector=>dialog.querySelector(selector);
 let pending=false,armed=false,cancelled=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{$('[data-restart]').disabled=pending||armed;$('[data-close]').disabled=pending;};
 const cancel=async()=>{
  cancelled=true;if(pending)return;
  pending=true;controls();
  try{if(armed){if(!link.connected){armed=false;dialog.close();return;}await link.command(0,0x86,Uint8Array.of(0));armed=false;}dialog.close();}
  catch(error){$('[data-status]').textContent=error.message+' Keep this connection open; a pending request expires after 30 seconds.';}
  finally{pending=false;controls();}
 };
 $('[data-restart]').onclick=async()=>{
  if(pending||armed||cancelled)return;
  pending=true;controls();
  try{
   armed=true;
   const reply=await link.command(0,0x86,Uint8Array.of(action));
   if(reply.length!==0)throw Error('Unexpected '+actionName.toLowerCase()+' acknowledgement.');
   if(cancelled){pending=false;await cancel();return;}
   $('[data-status]').textContent=actionName+' accepted. Ending Companion and waiting for device cleanup…';
   await link.close();armed=false;dialog.close();
  }catch(error){$('[data-status]').textContent=error.message+' '+actionName+' was not confirmed. Cancel to clear any pending request; do not retry automatically.';}
  finally{pending=false;controls();if(cancelled&&dialog.open&&!armed)dialog.close();}
 };
 $('[data-close]').onclick=()=>void cancel();dialog.addEventListener('cancel',event=>{event.preventDefault();void cancel();});
 dialog.addEventListener('close',()=>{dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();await done;
}
