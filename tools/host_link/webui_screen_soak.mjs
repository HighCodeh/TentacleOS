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


import assert from 'node:assert/strict';
import {ScreenFrames} from '../../firmware_c5/components/Applications/companion_web/src/screen.mjs';
import {parseFirmwareState} from '../../firmware_c5/components/Applications/companion_web/src/c5_status.mjs';
const ROUNDS=3,MIN_ROUND_MS=30000,FRAME_DEADLINE_MS=30000,POLL_MS=500,MAX_ROUNDS=10,MAX_ROUND_MS=600000;
export async function screenSoak(link,{rounds=ROUNDS,roundMs=MIN_ROUND_MS,wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),now=()=>performance.now(),report=value=>console.log(JSON.stringify(value))}={}){
 try{
  assert(Number.isInteger(rounds)&&rounds>=1&&rounds<=MAX_ROUNDS,'Invalid screen round count');
  assert(Number.isInteger(roundMs)&&roundMs>=MIN_ROUND_MS&&roundMs<=MAX_ROUND_MS,'Invalid screen round duration');
  for(let round=1;round<=rounds;round++){
   assert(link.connected,'Screen session lost');
   const decoder=new ScreenFrames(),started=now();let frames=0,width=0,height=0,streamError=null,attempted=false,lastFrameAt=started;
   const receive=event=>{
    const data=event.detail;if(data.category!==7||data.op!==4||!link.connected||streamError)return;
    try{const frame=decoder.accept(data.payload);if(frame){assert(now()-lastFrameAt<=FRAME_DEADLINE_MS,'No complete screen frame within 30 seconds');lastFrameAt=now();frames++;width=frame.width;height=frame.height;}}
    catch(error){streamError=error;}
   };
   link.addEventListener('stream',receive);
   try{
    attempted=true;await link.command(7,1);
    while(true){
     assert(link.connected,'Screen session lost');if(streamError)throw streamError;
     const elapsed=now()-started;
     assert(now()-lastFrameAt<FRAME_DEADLINE_MS,'No complete screen frame within 30 seconds');
     if(elapsed>=roundMs&&frames>0)break;
     await wait(POLL_MS);
     assert(link.connected,'Screen session lost');if(streamError)throw streamError;
     parseFirmwareState(await link.command(0,0x46));
    }
   }finally{
    link.removeEventListener('stream',receive);decoder.reset();
    if(attempted&&link.connected)await link.command(7,2);
   }
   assert(link.connected,'Screen session lost after stop');
   parseFirmwareState(await link.command(0,0x46));
   report({suite:'screen-soak',round,ok:true,width,height,frames,elapsedMs:Math.round(now()-started)});
  }
 }finally{await link.close();}
}
