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


import {RadioSurvey} from '../../firmware_c5/components/Applications/companion_web/src/radio_survey.mjs';
import {parseFirmwareState} from '../../firmware_c5/components/Applications/companion_web/src/c5_status.mjs';
const PASSES=3, PASS_TIMEOUT_MS=60000, STEP_MS=100, BETWEEN_PASSES_MS=3000;
export async function surveySoak(link,{now=()=>Date.now(),wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),report=value=>console.log(JSON.stringify(value))}={}){
 const started=now();let job,pass=0,phase='start',disconnectReason=null;
 const lost=event=>{disconnectReason=event.detail||'Companion disconnected';};
 link.addEventListener('disconnected',lost);
 const snapshot=()=>({suite:'survey-soak',pass,phase,elapsedMs:now()-started,disconnectReason});
 try{
  for(pass=1;pass<=PASSES;pass++){
   const deadline=now()+PASS_TIMEOUT_MS;job=new RadioSurvey(link,{wifi:true,continuous:false,now});
   for(;;){
    phase=job.phase;
    if(!link.connected)throw Error('Companion disconnected during survey');
    if(now()>=deadline)throw Error('Survey pass exceeded 60 seconds');
    const event=await job.step();phase=event.phase;
    if(event.phase==='complete'){
     phase='device-state';parseFirmwareState(await link.command(0,0x46));
     phase='complete';report({...snapshot(),ok:true,count:event.count});break;
    }
    await wait(STEP_MS);
   }
   job.dispose();job=null;
   if(pass<PASSES){phase='between-passes';await wait(BETWEEN_PASSES_MS);}
  }
 }catch(error){report({...snapshot(),ok:false,error:error.message});throw error;}
 finally{
  job?.stopAfterPass();job?.dispose();link.removeEventListener('disconnected',lost);
  // The finite firmware scan has no abort command; close retires its owning session.
  await link.close();
 }
}
