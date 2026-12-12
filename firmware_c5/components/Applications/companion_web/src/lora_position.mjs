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


import {encodeLoRaPosition,parseLoRaPosition} from './lora.mjs';

export function bindLoRaPosition(link,root,run,{meshcore=false}={}){
 const prefix=meshcore?'mc-position-':'mt-position-';
 const field=name=>root.querySelector('#'+prefix+name);
 const controls=Object.fromEntries(['read','enabled','lat','lon','alt','save','status','form'].map(name=>[name,field(name)]));
 let active=false,loaded=false,pending=false,epoch=0,disposed=false;
 const mounted=()=>!disposed&&controls.status.isConnected;
 const refresh=()=>{
  if(!mounted())return;
  controls.read.disabled=!active||pending;
  for(const name of ['enabled','lat','lon','alt','save'])controls[name].disabled=!active||!loaded||pending;
 };
 const setActive=value=>{
  if(active!==value){epoch++;loaded=false;}
  active=value;
  if(mounted()&&!active)controls.status.textContent=`Join ${meshcore?'MeshCore':'Meshtastic'}, then read the saved position.`;
  refresh();
 };
 const request=async(data)=>{
  if(!mounted()||!active||pending)return;
  const generation=epoch;pending=true;loaded=false;refresh();
  controls.status.textContent=data?'Saving position…':'Reading saved position…';
  try{
   const value=parseLoRaPosition(await link.command(13,meshcore?(data?0x2B:0x2A):(data?0x29:0x28),data));
   if(!mounted()||generation!==epoch)return;
   controls.enabled.checked=value.enabled;controls.lat.value=value.latitude;controls.lon.value=value.longitude;controls.alt.value=value.altitude;
   loaded=true;controls.status.textContent=data?'Position saved.':'Saved position loaded.';
  }catch(error){
   if(!mounted()||generation!==epoch)return;
   controls.status.textContent=error.message;throw error;
  }finally{pending=false;refresh();}
 };
 controls.read.onclick=()=>run(()=>request());
 controls.form.onsubmit=event=>{
  event.preventDefault();if(!mounted()||!active||!loaded||pending)return;
  return run(()=>{
   for(const name of (meshcore?['lat','lon']:['lat','lon','alt']))if(!String(controls[name].value).trim())throw new Error('Enter all coordinates before saving.');
   return request(encodeLoRaPosition({enabled:controls.enabled.checked,latitude:Number(controls.lat.value),longitude:Number(controls.lon.value),altitude:meshcore?0:Number(controls.alt.value)}));
  });
 };
 refresh();
 return {setActive,dispose(){epoch++;setActive(false);disposed=true;controls.read.onclick=null;controls.form.onsubmit=null;}};
}
