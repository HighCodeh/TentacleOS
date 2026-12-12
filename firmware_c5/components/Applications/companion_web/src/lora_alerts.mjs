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


export function bindLoRaAlerts(link,root,run){
 const read=root.querySelector('[data-alerts-read]'),toggle=root.querySelector('[data-alerts-toggle]'),status=root.querySelector('[data-alerts-status]');
 let busy=false,loaded=false,disposed=false,epoch=0;
 const mounted=()=>!disposed&&status.isConnected;
 const connectionChanged=()=>{epoch++;loaded=false;if(mounted())refresh();};
 const refresh=()=>{read.disabled=busy||!link.connected;toggle.disabled=busy||!loaded||!link.connected;};
 const request=async value=>{
  if(busy||!mounted()||!link.connected)return;
  const generation=epoch;busy=true;loaded=false;refresh();
  try{
   const data=await link.command(13,value===undefined?0x2C:0x2D,value===undefined?undefined:Uint8Array.of(Number(value)));
   if(!mounted()||!link.connected||generation!==epoch)return;
   if(data.length!==1||data[0]>1)throw new Error('Invalid message-alert preference.');
   toggle.checked=!!data[0];loaded=true;status.textContent=value===undefined?'Saved preference loaded.':'Message-alert preference saved.';
  }catch(error){if(!mounted()||generation!==epoch)return;status.textContent=error.message;throw error;}
  finally{busy=false;if(mounted())refresh();}
 };
 read.onclick=()=>run(()=>request());toggle.onchange=()=>{if(!loaded||busy)return;return run(()=>request(toggle.checked));};
 link.addEventListener('disconnected',connectionChanged);
 link.addEventListener('connected',connectionChanged);
 refresh();
 return {dispose(){disposed=true;epoch++;read.onclick=null;toggle.onchange=null;link.removeEventListener('disconnected',connectionChanged);link.removeEventListener('connected',connectionChanged);}};
}
