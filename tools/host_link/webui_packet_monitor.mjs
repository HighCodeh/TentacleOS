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
import {WifiMonitorSession} from '../../firmware_c5/components/Applications/companion_web/src/wifi_monitor.mjs';
import {parseFirmwareState} from '../../firmware_c5/components/Applications/companion_web/src/c5_status.mjs';
const ROUNDS=2,POLLS=4,POLL_MS=250;
export async function packetMonitorSuite(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),report=value=>console.log(JSON.stringify(value))}={}){
 for(let round=1;round<=ROUNDS;round++){
  assert(link.connected,'Session lost; packet monitor stopped');
  const session=new WifiMonitorSession(link);let state;
  try{
   await session.start(false);
   for(let poll=0;poll<POLLS;poll++){
    await wait(POLL_MS);state=await session.read();assert(state,'Monitor stopped before snapshot');
    assert(Number.isInteger(state.channel)&&state.channel>=1&&state.channel<=196,'Invalid monitor channel');
    for(const value of [state.packets,state.deauths,state.bufferBytes,state.beacons,state.probeRequests,state.probeResponses,state.data,state.control,state.management,state.band2,state.band5,state.accessPoints])
     assert(Number.isInteger(value)&&value>=0&&value<=0xffffffff,'Invalid monitor counter');
    assert.equal(state.channels.length,39,'Invalid monitor channel table');
   }
  }finally{
   try{await session.stop();}catch(error){await link.close();throw error;}
  }
  assert(link.connected,'Session lost after packet monitor cleanup');
  parseFirmwareState(await link.command(0,0x46));
  report({suite:'packet-monitor',round,ok:true,polls:POLLS,channel:state.channel,packets:state.packets,beacons:state.beacons,record:false});
 }
}
