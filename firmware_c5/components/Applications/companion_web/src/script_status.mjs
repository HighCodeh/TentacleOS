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

const HEADER_SIZE=16, NAME_MAX=63, ERROR_MAX=191, OUTPUT_MAX=2800;
const results=['Completed','Error','Stopped','Out of memory','Invalid request'];
const permissions=[[1,'Read microSD files'],[4,'Transmit / control radios'],[8,'Receive / scan radios'],[16,'Send Bluetooth HID keys'],[32,'Control LED (screen takeover blocked)']];
const decode=new TextDecoder();

export function validateScriptFile(file){
 if(!file||typeof file.name!=='string'||file.path!=='/sdcard/scripts/'+file.name)throw new Error('Scripts must be directly in /sdcard/scripts.');
 if(file.name.length>NAME_MAX||! /^[A-Za-z0-9_-][A-Za-z0-9_.-]*\.(js|lua)$/.test(file.name))throw new Error('Use a script name of up to 63 characters: letters, numbers, underscore, hyphen or dot, ending in .js or .lua.');
 return file.name;
}

export function scriptPermissions(mask){
 const names=permissions.filter(([bit])=>mask&bit).map(([,name])=>name);
 const unknown=(mask&~0x3d)>>>0;
 if(unknown)names.push(`Unsupported permissions: 0x${unknown.toString(16)}`);
 return names.length?names:['No additional permissions'];
}

export function parseScriptStatus(data){
 if(!(data instanceof Uint8Array)||data.length<HEADER_SIZE)throw new Error('Invalid interpreter status.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 const nameLength=data[11],errorLength=data[12],textLength=view.getUint16(13,true);
 if(data[0]>1||data[1]>1||data[15]>1||data[2]>=results.length||nameLength>NAME_MAX||errorLength>ERROR_MAX||textLength>OUTPUT_MAX||data.length!==HEADER_SIZE+nameLength+errorLength+textLength)throw new Error('Invalid interpreter output.');
 const name=decode.decode(data.subarray(HEADER_SIZE,HEADER_SIZE+nameLength));
 const error=decode.decode(data.subarray(HEADER_SIZE+nameLength,HEADER_SIZE+nameLength+errorLength));
 return {running:!!data[0],consent:!!data[1],generation:view.getUint32(3,true),caps:view.getUint32(7,true),name,
   status:data[1]?'Permission required':data[0]?'Running':data[2]===2?'Stopped':error||results[data[2]],
   detail:error,
   output:(data[15]?'… earlier output omitted\n':'')+decode.decode(data.subarray(HEADER_SIZE+nameLength+errorLength))};
}
