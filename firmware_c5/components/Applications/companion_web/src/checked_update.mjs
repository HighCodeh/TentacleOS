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

const POLL_MS=200;
export async function checkedUpdate(link,payload,{startOp,statusOp,label,wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),now=()=>Date.now(),timeout=15000}) {
 let disconnected=false;
 const onDisconnect=()=>{disconnected=true;};
 const requireSession=()=>{if(disconnected)throw new Error(`${label} connection ended. Reconnect and check Highboy before retrying.`);};
 link.addEventListener?.('disconnected',onDisconnect);
 try{
 const response=await link.command(0,startOp,payload);
 requireSession();
 if(response.length!==4||new DataView(response.buffer,response.byteOffset,4).getUint32(0,true)===0)throw new Error(`Invalid ${label} update ticket.`);
 const deadline=now()+timeout;
 for(;;){
  requireSession();
  const status=await link.command(0,statusOp,response);
  requireSession();
  if(status.length!==5||status[0]>1)throw new Error(`Invalid ${label} update status.`);
  if(!status[0]){const error=new DataView(status.buffer,status.byteOffset,5).getInt32(1,true);if(error)throw new Error(`${label} could not be applied or saved (0x${(error>>>0).toString(16)}).`);return;}
  if(now()>=deadline)throw new Error(`${label} update is still pending. Check Highboy before retrying.`);
  await wait(POLL_MS);
 }
 }finally{link.removeEventListener?.('disconnected',onDisconnect);}
}
