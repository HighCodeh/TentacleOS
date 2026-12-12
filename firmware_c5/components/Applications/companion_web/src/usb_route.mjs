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

const SET=0x87,STATUS=0x88;
export function parseUsbRoute(data){
 if(data.length!==8||data[0]!==1||data[1]>1||data[2]>1||data[3]>1)throw Error('Invalid USB routing status.');
 return {native:!!data[1],owned:!!data[2],pending:!!data[3],error:new DataView(data.buffer,data.byteOffset,8).getInt32(4,true)};
}
export async function readUsbRoute(link){return parseUsbRoute(await link.command(0,STATUS));}
export async function setUsbRoute(link,native,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 if(typeof native!=='boolean')throw Error('Choose a USB route.');
 const reply=await link.command(0,SET,Uint8Array.of(Number(native)));
 if(reply.length)throw Error('Unexpected USB routing acknowledgement. Refresh before retrying.');
 for(let attempt=0;attempt<40;attempt++){
  const state=await readUsbRoute(link);
  if(!state.pending){
   if(state.error!==0)throw Error('USB route failed: 0x'+(state.error>>>0).toString(16));
   if(state.native!==native)throw Error('USB route was not confirmed.');
   return state;
  }
  await wait(250);
 }
 throw Error('USB switch is still pending. Refresh status before retrying.');
}
export async function showUsbRoute(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>USB connection</h2><p>Choose Native USB for the P4 serial interface, or UART bridge for the usual serial ports. WebUI stays on Wi-Fi.</p><dl class="details"><div><dt>Confirmed route</dt><dd data-route>Reading…</dd></div></dl><p data-status role="status">Checking USB ownership…</p><div class="toolbar"><button data-native disabled>Native USB</button><button data-uart disabled>UART bridge</button><button data-refresh>Refresh status</button></div><p class="notice">Stop USB tools before switching. The previous route returns when you disconnect Companion.</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let busy=false,closing=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=disabled=>{for(const selector of ['[data-native]','[data-uart]','[data-refresh]'])$(selector).disabled=disabled;};
 const perform=async action=>{
  if(busy)return;busy=true;controls(true);
  try{
   const state=await action();
   $('[data-route]').textContent=state.native?'P4 native USB':'CP2105 UART bridge';
   $('[data-status]').textContent=state.pending?'Switch pending. Refresh to check completion.':state.error?'USB error: 0x'+(state.error>>>0).toString(16):state.owned?'Route confirmed for this Companion session.':'Current device route.';
   controls(state.pending);$('[data-refresh]').disabled=false;
  }catch(error){$('[data-route]').textContent='Unavailable';$('[data-status]').textContent=error.message;$('[data-refresh]').disabled=false;}
  finally{busy=false;if(closing)dialog.close();}
 };
 $('[data-native]').onclick=()=>void perform(()=>setUsbRoute(link,true));
 $('[data-uart]').onclick=()=>void perform(()=>setUsbRoute(link,false));
 $('[data-refresh]').onclick=()=>void perform(()=>readUsbRoute(link));
 const close=()=>{closing=true;if(!busy)dialog.close();};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 dialog.addEventListener('close',()=>{dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();void perform(()=>readUsbRoute(link));await done;
}
