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

const text = new TextDecoder('utf-8', {fatal:true});
const viewOf = data => new DataView(data.buffer, data.byteOffset, data.byteLength);
export function parseDiagnostics(data) {
  const extended=data[0]===2;
  if(data.length!==(extended?52:48) || (!extended&&data[0]!==1) || (data[1]&~(extended?15:7))!==0 || data[2] || data[3])throw new Error('Invalid diagnostics response.');
  const view=viewOf(data), result={c5Alive:!!(data[1]&1),bootLoop:!!(data[1]&2),requiredOk:!!(data[1]&4)};
  const fields=['uptime','internalFree','internalLargest','internalMinimum','psramFree','psramLargest','psramMinimum','dmaFree','boots','panics','abnormalBoots'];
  fields.forEach((name,index)=>{result[name]=view.getUint32(4+index*4,true);});
  result.dieTemperature=extended&&(data[1]&8)?view.getInt32(48,true)/1000:null;
  if(result.dieTemperature!==null&&(result.dieTemperature< -100||result.dieTemperature>200))throw Error('Invalid die temperature.');
  return result;
}
export function parseBootMap(data) {
  if(!data.length || data[0]>24)throw new Error('Invalid boot map.');
  const view=viewOf(data), stages=[];let offset=1;
  for(let index=0;index<data[0];index++){
    if(offset+6>data.length || data[offset]>1)throw new Error('Invalid boot stage.');
    const required=!!data[offset++],error=view.getInt32(offset,true);offset+=4;
    const length=data[offset++];if(length>63 || offset+length>data.length)throw new Error('Invalid boot stage name.');
    stages.push({required,error,name:text.decode(data.subarray(offset,offset+length))});offset+=length;
  }
  if(offset!==data.length)throw new Error('Unexpected boot map data.');
  return stages;
}
export function parseLastCrash(data) {
  if(data.length<24 || (data[0]&~3)!==0)throw new Error('Invalid crash report.');
  const taskLength=data[22],reasonLength=data[23];
  if(taskLength>16 || reasonLength>63 || data.length!==24+taskLength+reasonLength)throw new Error('Invalid crash text.');
  const view=viewOf(data), result={crashed:!!(data[0]&1),hasDump:!!(data[0]&2),reasonCode:data[1],task:text.decode(data.subarray(24,24+taskLength)),reason:text.decode(data.subarray(24+taskLength))};
  ['pc','mcause','mtval','ra','sp'].forEach((name,index)=>{result[name]=view.getUint32(2+index*4,true);});
  return result;
}
