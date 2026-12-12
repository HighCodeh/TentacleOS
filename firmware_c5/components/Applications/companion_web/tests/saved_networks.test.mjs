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
import {parseSavedNetworks,listSavedNetworks,forgetSavedNetwork} from '../src/saved_networks.mjs';
function packet(names,more=false){const data=new Uint8Array(2+names.length*33);data[0]=more;data[1]=names.length;names.forEach((name,index)=>data.set(new TextEncoder().encode(name),2+index*33));return data;}
test('saved names preserve UTF-8 and explicit pagination, without credential fields',()=>{
 assert.deepEqual(parseSavedNetworks(packet(['Café','<b>network</b>'])),{more:false,names:['Café','<b>network</b>']});
 assert.deepEqual(parseSavedNetworks(packet([])),{more:false,names:[]});
 assert.equal(parseSavedNetworks(packet(['a','b','c','d','e','f'],true)).more,true);
});
test('malformed saved-network pages cannot advance pagination',()=>{
 for(const data of [new Uint8Array(),Uint8Array.of(2,0),Uint8Array.of(0,7),packet(['']),packet(['a'],true),new Uint8Array(36)])assert.throws(()=>parseSavedNetworks(data));
 const invalid=packet(['a']);invalid.fill(255,2);assert.throws(()=>parseSavedNetworks(invalid));
});
test('saved list sends a bounded little-endian offset',async()=>{
 let request;const link={command:async(...args)=>{request=args;return packet(['Home']);}};
 assert.deepEqual(await listSavedNetworks(link,258),{more:false,names:['Home']});
 assert.deepEqual(request,[1,0x62,Uint8Array.of(2,1)]);
 for(const offset of [-1,65536,0.5,NaN])await assert.rejects(listSavedNetworks(link,offset));
});

test('forget waits for persisted completion and sends only one mutation',async()=>{
 const commands=[];let polls=0;
 const link={command:async(category,op,payload)=>{commands.push([category,op,payload]);return op===0x63?Uint8Array.of(42,0,0,0):Uint8Array.of(++polls===1?1:0,0,0,0,0);}};
 await forgetSavedNetwork(link,'Café',{wait:async()=>{}});
 assert.deepEqual(commands.map(command=>command[1]),[0x63,0x64,0x64]);
 assert.equal(new TextDecoder().decode(commands[0][2]),'Café');
 assert.deepEqual(commands[2][2],Uint8Array.of(42,0,0,0));
});
test('forget errors and malformed acknowledgements never become success',async()=>{
 for(const name of ['', 'a'.repeat(33), 'bad\0name'])await assert.rejects(forgetSavedNetwork({command:()=>assert.fail()},name));
 for(const ticket of [new Uint8Array(3),new Uint8Array(4)])await assert.rejects(forgetSavedNetwork({command:async()=>ticket},'Home'),/ticket/);
 for(const status of [new Uint8Array(4),Uint8Array.of(2,0,0,0,0),Uint8Array.of(0,255,255,255,255)]){
  await assert.rejects(forgetSavedNetwork({command:async(_,op)=>op===0x63?Uint8Array.of(1,0,0,0):status},'Home'));
 }
});
test('pending deletion times out without reissuing delete',async()=>{
 let clock=0,deletes=0;
 const link={command:async(_,op)=>{if(op===0x63){deletes++;return Uint8Array.of(1,0,0,0);}return Uint8Array.of(1,0,0,0,0);}};
 await assert.rejects(forgetSavedNetwork(link,'Home',{timeout:400,now:()=>clock,wait:async ms=>{clock+=ms;}}),/still pending/);
 assert.equal(deletes,1);
});
