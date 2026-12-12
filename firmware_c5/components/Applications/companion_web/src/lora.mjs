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


export function parseLoRaNodes(data){
 if(data.length<3)throw new Error('Invalid LoRa node list.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),total=view.getUint16(0,true),count=data[2],nodes=[];let offset=3;
 if(count>16||total>150)throw new Error('Invalid node count.');
 for(let i=0;i<count;i++){
  if(offset+13>data.length)throw new Error('Incomplete node metadata.');
  const index=view.getUint16(offset,true),nameLength=data[offset+2],identityLength=data[offset+3],flags=data[offset+4];
  if(index>=total||nameLength>32||![4,32].includes(identityLength)||offset+13+nameLength+identityLength>data.length)throw new Error('Invalid node identity.');
  nodes.push({index,name:new TextDecoder().decode(data.slice(offset+13,offset+13+nameLength)),identity:data.slice(offset+13+nameLength,offset+13+nameLength+identityLength),hasRF:!!(flags&1),hasSeen:!!(flags&2),rssi:view.getInt16(offset+5,true),snr:view.getInt16(offset+7,true)/100,age:view.getUint32(offset+9,true)});
  offset+=13+nameLength+identityLength;
 }
 if(offset!==data.length)throw new Error('Unexpected node bytes.');return {total,nodes};
}
export function parseLoRaStatus(data){
 if(data.length!==14||data[0]>2)throw new Error('Invalid LoRa status.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 return {protocol:['Stopped','Meshtastic','MeshCore'][data[0]],owned:!!data[1],running:!!data[2],queued:view.getUint16(3,true),processing:!!data[5],completed:view.getUint32(6,true),error:view.getUint32(10,true)};
}
export function parseMeshConfig(data){
 if(data.length!==11)throw new Error('Invalid MeshCore configuration.');const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 return {frequency:view.getUint32(0,true),bandwidth:view.getUint32(4,true),sf:data[8],cr:data[9],power:view.getInt8(10)};
}
export function encodeMeshConfig(config){
 const {frequency,bandwidth,sf,cr,power}=config;
 if(!Number.isInteger(frequency)||frequency<150000000||frequency>960000000||![7810,10420,15630,20830,31250,41670,62500,125000,250000,500000].includes(bandwidth)||!Number.isInteger(sf)||sf<5||sf>12||!Number.isInteger(cr)||cr<5||cr>8||!Number.isInteger(power)||power< -9||power>22)throw new Error('Invalid MeshCore radio parameters.');
 const data=new Uint8Array(11),view=new DataView(data.buffer);view.setUint32(0,frequency,true);view.setUint32(4,bandwidth,true);data[8]=sf;data[9]=cr;view.setInt8(10,power);return data;
}

export function parseMeshtasticOptions(data,kind){
 if(![0,1,2].includes(kind)||data.length<3||data[0]!==kind||!data[2])throw new Error('Invalid Meshtastic options.');
 const options=[];let offset=3;
 for(let index=0;index<data[2];index++){
  if(offset+2>data.length)throw new Error('Incomplete Meshtastic option.');
  const id=data[offset++],length=data[offset++];
  if(id!==index||!length||length>32||offset+length>data.length)throw new Error('Invalid Meshtastic option.');
  options.push({id,name:new TextDecoder().decode(data.subarray(offset,offset+length))});offset+=length;
 }
 if(offset!==data.length||data[1]>=options.length)throw new Error('Invalid Meshtastic selection.');
 return {selected:data[1],options};
}


export function parseMeshtasticChannel(data,index){
 if(data.length<9||data[0]!==index||index<0||index>7||data[1]>1||data[2]>2||data[8]>31||data.length!==9+data[8])throw new Error('Invalid Meshtastic channel.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 return {index,used:!!data[1],role:['Disabled','Primary','Secondary'][data[2]],hash:data[3],id:view.getUint32(4,true),name:new TextDecoder().decode(data.subarray(9))};
}
export function encodeMeshtasticChannel(index,name){
 if(!Number.isInteger(index)||index<0||index>7)throw new Error('Invalid channel slot.');
 if(name===null)return Uint8Array.of(index,0);
 const bytes=new TextEncoder().encode(name);
 if(!bytes.length||bytes.length>31||bytes.includes(0))throw new Error('Use 1–31 UTF-8 bytes for the channel name.');
 return Uint8Array.from([index,1,...bytes]);
}

export function parseLoRaTelemetry(data){
 if(data.length!==10||data[0]!==1||(data[1]&~7)||(!(data[1]&1)&&data[1]))throw new Error('Invalid LoRa telemetry.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 return {running:!!(data[1]&1),rssi:data[1]&2?view.getInt16(2,true):null,
 received:data[1]&4?view.getUint16(4,true):null,crcErrors:data[1]&4?view.getUint16(6,true):null,headerErrors:data[1]&4?view.getUint16(8,true):null};
}

export function encodeLoRaPosition({enabled,latitude,longitude,altitude}){
 if(typeof enabled!=='boolean'||!Number.isFinite(latitude)||Math.abs(latitude)>90||!Number.isFinite(longitude)||Math.abs(longitude)>180||!Number.isInteger(altitude)||altitude< -2147483648||altitude>2147483647)throw new Error('Use latitude −90…90, longitude −180…180 and an integer altitude in meters.');
 const data=new Uint8Array(13),view=new DataView(data.buffer);data[0]=Number(enabled);view.setInt32(1,Math.round(latitude*1e7),true);view.setInt32(5,Math.round(longitude*1e7),true);view.setInt32(9,altitude,true);return data;
}
export function parseLoRaPosition(data){
 if(data.length!==13||data[0]>1)throw new Error('Invalid Meshtastic position.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),position={enabled:!!data[0],latitude:view.getInt32(1,true)/1e7,longitude:view.getInt32(5,true)/1e7,altitude:view.getInt32(9,true)};
 encodeLoRaPosition(position);return position;
}
