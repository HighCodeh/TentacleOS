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

const SCAN_TIMEOUT_MS = 45000;
const RESULT_LIMIT = 256;
const BLUETOOTH_SCAN_MS = Uint8Array.of(0x88,0x13,0,0);
export class RadioSurvey {
  constructor(link,{wifi=true,continuous=wifi,now=()=>Date.now()}={}) {
    this.link=link;this.wifi=wifi;this.continuous=continuous;this.now=now;
    this.phase='start';this.cancelled=false;this.records=[];this.count=0;this.deadline=0;
  }
  dispose(){this.cancelled=true;this.phase='stopped';}
  stopAfterPass(){
    this.continuous=false;
    if(this.phase==='start'){this.dispose();return true;}
    return false;
  }
  async step(){
    if(this.cancelled || this.phase==='stopped')return {phase:'stopped'};
    const phase=this.phase;let response;
    if(phase==='start'){
      await this.link.command(this.wifi?1:2,this.wifi?0x2a:0x50,this.wifi?new Uint8Array():BLUETOOTH_SCAN_MS);
      if(this.cancelled)return {phase:'stopped'};
      this.records=[];this.count=0;this.deadline=this.now()+SCAN_TIMEOUT_MS;this.phase='wait';
      return {phase:'scanning'};
    }
    if(phase==='wait'){
      response=await this.link.command(this.wifi?1:2,this.wifi?0x50:0x7f);
      if(this.cancelled)return {phase:'stopped'};
      if(response.length!==1 || response[0]>1)throw new Error('Invalid scan status.');
      if(response[0]){if(this.now()>this.deadline)throw new Error('Scan did not finish in time. The current radio pass may still be finishing.');return {phase:'scanning'};}
      this.phase='count';return {phase:'reading',count:0,index:0};
    }
    if(phase==='count'){
      response=await this.link.command(0,5,Uint8Array.of(255,255));
      if(this.cancelled)return {phase:'stopped'};
      if(response.length!==2)throw new Error('Invalid scan count.');
      this.count=new DataView(response.buffer,response.byteOffset,2).getUint16(0,true);
      if(this.count>RESULT_LIMIT)throw new Error('Unexpected scan result count.');
      this.phase=this.count?'records':'complete';return {phase:'reading',count:this.count,index:0};
    }
    if(phase==='records'){
      const index=this.records.length;
      response=await this.link.command(0,5,Uint8Array.of(index&255,index>>8));
      if(this.cancelled)return {phase:'stopped'};
      if(response.length!==(this.wifi?49:172))throw new Error('Invalid scan record.');
      const record=response.slice();this.records.push(record);
      if(this.records.length===this.count)this.phase='complete';
      return {phase:'record',record,index,count:this.count};
    }
    if(phase==='complete'){
      this.phase=this.continuous?'start':'stopped';
      return {phase:'complete',count:this.count,repeat:this.continuous};
    }
    throw new Error('Invalid survey state.');
  }
}
