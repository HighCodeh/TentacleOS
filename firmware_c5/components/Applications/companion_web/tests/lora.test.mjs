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


import test from 'node:test';
import assert from 'node:assert/strict';
import {encodeLoRaPosition,parseLoRaPosition,parseLoRaTelemetry,parseLoRaNodes,parseLoRaStatus,parseMeshConfig,encodeMeshConfig} from '../src/lora.mjs';
test('MeshCore settings retain signed power and native Hz values',()=>{
 const config={frequency:433920000,bandwidth:62500,sf:9,cr:6,power:-9};assert.deepEqual(parseMeshConfig(encodeMeshConfig(config)),config);
 for(const patch of [{frequency:0},{bandwidth:1234},{sf:13},{cr:4},{power:23}])assert.throws(()=>encodeMeshConfig({...config,...patch}));
});
test('LoRa node list preserves peer identity and distinguishes contacts from RF observations',()=>{
 const data=new Uint8Array(21),view=new DataView(data.buffer);data[0]=1;data[2]=1;data[5]=1;data[6]=4;data[7]=3;view.setInt16(8,-91,true);view.setInt16(10,-125,true);view.setUint32(12,30,true);data[16]=65;data.set([1,2,3,4],17);
 const {nodes}=parseLoRaNodes(data);assert.equal(nodes[0].name,'A');assert.equal(nodes[0].rssi,-91);assert.equal(nodes[0].snr,-1.25);assert.equal(nodes[0].age,30);assert.deepEqual(nodes[0].identity,Uint8Array.of(1,2,3,4));assert.ok(nodes[0].hasRF);
 for(let i=0;i<data.length;i++)assert.throws(()=>parseLoRaNodes(data.slice(0,i)));
 data[7]=0;assert.equal(parseLoRaNodes(data).nodes[0].hasRF,false);
 data[6]=33;assert.throws(()=>parseLoRaNodes(data));
});
test('queue status does not confuse submission with peer delivery',()=>{
 const data=new Uint8Array(14),view=new DataView(data.buffer);data[0]=2;data[1]=1;data[2]=1;view.setUint16(3,2,true);data[5]=1;view.setUint32(6,7,true);view.setUint32(10,0x107,true);
 assert.deepEqual(parseLoRaStatus(data),{protocol:'MeshCore',owned:true,running:true,queued:2,processing:true,completed:7,error:0x107});assert.throws(()=>parseLoRaStatus(data.slice(1)));
});

test('radio telemetry distinguishes unavailable samples from valid zero counters',()=>{
 const data=new Uint8Array(10),view=new DataView(data.buffer);data[0]=1;
 assert.deepEqual(parseLoRaTelemetry(data),{running:false,rssi:null,received:null,crcErrors:null,headerErrors:null});
 data[1]=7;view.setInt16(2,-103,true);view.setUint16(4,65535,true);view.setUint16(8,9,true);
 assert.deepEqual(parseLoRaTelemetry(data),{running:true,rssi:-103,received:65535,crcErrors:0,headerErrors:9});
 data[1]=1;assert.equal(parseLoRaTelemetry(data).received,null);
 for(const flags of [2,4,6,8,255]){data[1]=flags;assert.throws(()=>parseLoRaTelemetry(data));}
 data[1]=7;for(let length=0;length<10;length++)assert.throws(()=>parseLoRaTelemetry(data.subarray(0,length)));
 data[0]=2;assert.throws(()=>parseLoRaTelemetry(data));
});

test('fixed positions preserve signed coordinates and reject invalid coordinates before sending',()=>{
 const position={enabled:true,latitude:-23.1234567,longitude:-180,altitude:-500};assert.deepEqual(parseLoRaPosition(encodeLoRaPosition(position)),position);
 for(const patch of [{latitude:91},{longitude:-181},{altitude:1.2},{altitude:2147483648},{latitude:NaN},{enabled:1}])assert.throws(()=>encodeLoRaPosition({...position,...patch}));
 const data=encodeLoRaPosition(position);for(let length=0;length<13;length++)assert.throws(()=>parseLoRaPosition(data.subarray(0,length)));
 data[0]=2;assert.throws(()=>parseLoRaPosition(data));
});
