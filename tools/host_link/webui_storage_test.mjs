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
import {parseStorageTest} from '../../firmware_c5/components/Applications/companion_web/src/storage_test.mjs';
import {parseFirmwareState} from '../../firmware_c5/components/Applications/companion_web/src/c5_status.mjs';
import {listPageInfo} from '../../firmware_c5/components/Applications/companion_web/src/files.mjs';

const START=0x75,STATUS=0x76,STOP=0x77,CANCELLED=0x103;
const DEADLINE_MS=60000,POLL_MS=100,COMPLETE=100;
const SCRATCH_NAME='.hb_bench.tmp',MAX_DIRECTORY_PAGES=1024;
async function verifyScratchAbsent(link,now){
 const deadline=now()+DEADLINE_MS;let offset=0;
 for(let page=0;page<MAX_DIRECTORY_PAGES;page++){
  assert(link.connected,'Storage session lost during cleanup verification');
  assert(now()<deadline,'Storage cleanup verification deadline exceeded');
  const {entries,hasMore}=await listPageInfo(link,'/sdcard',offset);
  assert(!entries.some(entry=>entry.name===SCRATCH_NAME),'SD benchmark temporary file remains; leaving it untouched');
  if(!hasMore)return;
  offset+=entries.length;
 }
 throw Error('Storage cleanup directory page limit exceeded');
}
export async function storageTestSuite(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),now=()=>performance.now(),report=value=>console.log(JSON.stringify(value))}={}){
 let needsStop=false;
 try{
  for(const cancel of [false,true,false]){
   assert(link.connected,'Storage session lost');
   await verifyScratchAbsent(link,now);
   needsStop=true;
   const ticket=await link.command(0,START);
   assert.equal(ticket.length,4,'Invalid storage ticket');
   assert.notEqual(new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true),0,'Empty storage ticket');
   const deadline=now()+DEADLINE_MS;
   let state;
   do{
    assert(link.connected,'Storage session lost');
    assert(now()<deadline,'Storage test deadline exceeded');
    state=parseStorageTest(await link.command(0,cancel?STOP:STATUS,cancel?new Uint8Array():ticket));
    if(state.pending)await wait(POLL_MS);
   }while(state.pending);
   needsStop=false;
   if(cancel){
    assert(state.cancelled&&state.error===CANCELLED,'Cancellation was not observed before completion');
   }else{
    assert.equal(state.error,0,'Storage verification failed');
    assert.equal(state.percent,COMPLETE,'Storage verification incomplete');
    assert(!state.cancelled,'Unexpected cancellation');
    assert(state.read>0&&state.write>0,'Missing throughput results');
   }
   parseFirmwareState(await link.command(0,0x46));
   await verifyScratchAbsent(link,now);
   report({suite:'storage-test',cancel,ok:true,scratchAbsent:true,...state});
  }
 }finally{
  if(needsStop&&link.connected){
   try{
    const deadline=now()+DEADLINE_MS;let state;
    do{
     assert(now()<deadline,'Storage cleanup deadline exceeded');
     state=parseStorageTest(await link.command(0,STOP));
     if(state.pending)await wait(POLL_MS);
    }while(state.pending);
   }catch(error){await link.close();throw error;}
  }
 }
}
