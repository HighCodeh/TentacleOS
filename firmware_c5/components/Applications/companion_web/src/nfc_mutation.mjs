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

export function parseMutationStatus(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==6||bytes[0]>1||bytes[1]>1)throw Error('Invalid NFC storage status.');
 return {pending:!!bytes[0],cancelled:!!bytes[1],error:new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getInt32(2,true)};
}
export async function showNFCMutation(link,dialog,options,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const $=selector=>dialog.querySelector(selector);
 let pending=false,needsStop=false,closing=false,closed=false,changed=false,ticket=null,finish;
 const done=new Promise(resolve=>finish=resolve);
 const controls=()=>{$('[data-delete]').disabled=pending||needsStop||changed;options.controls?.(pending||needsStop||changed);$('[data-close]').disabled=false;};
 const report=(message,error=false)=>{if(!closed){$('[data-status]').textContent=message;$('[data-status]').classList.toggle('error',error);}};
 const poll=async()=>{
  for(;;){
   const bytes=await link.command(0x12,closing?0x13:0x12,closing?new Uint8Array():ticket);
   if(closed)return;
   const status=parseMutationStatus(bytes);
   if(!status.pending){
    needsStop=false;
    if(!ticket)report(options.uncertain);
    else if(status.error)report(options.failure+' (0x'+(status.error>>>0).toString(16)+'). '+options.recovery,true);
    else report(status.cancelled?'Operation cancelled.':options.success);
    if(closing)dialog.close();
    return;
   }
   report(closing?options.stopping:options.working);
   await wait(250);if(closed)return;
  }
 };
 const execute=async start=>{
  if(pending||closed)return;pending=true;controls();
  try{
   if(start){
    const request=options.request();
    changed=true;needsStop=true;
    const reply=await link.command(0x12,options.op,request);if(closed)return;
    if(reply.length!==4||new DataView(reply.buffer,reply.byteOffset,reply.byteLength).getUint32(0,true)===0)throw Error('Invalid storage ticket.');
    ticket=reply;
   }
   await poll();
  }catch(error){report(error.message+(needsStop?' Close again to confirm storage cleanup.':''),true);}
  finally{pending=false;if(closed)finish();else{controls();$('[data-close]').textContent=needsStop?'Wait for cleanup':'Close';}}
 };
 const close=()=>{
  if(closed)return;closing=true;
  if(pending){report('Waiting for the current request, then storage cleanup…');return;}
  if(needsStop)void execute(false);else dialog.close();
 };
 $('[data-delete]').onclick=()=>{if(!changed&&!pending&&!closed)void execute(true);};$('[data-close]').onclick=close;
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 const lost=()=>dialog.close();link.addEventListener?.('disconnected',lost);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',lost);dialog.remove();if(!pending)finish();},{once:true});
 document.body.append(dialog);dialog.showModal();await done;return changed;
}
