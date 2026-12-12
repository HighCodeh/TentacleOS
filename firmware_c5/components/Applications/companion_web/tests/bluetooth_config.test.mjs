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
import {parseBluetoothConfig,encodeBluetoothConfig} from '../src/bluetooth_config.mjs';
const limits={nameLimit:29,peerLimit:3};
test('Bluetooth settings use C5 limits and padded native payload',()=>{
 const data=encodeBluetoothConfig('Highboy',2,limits);assert.equal(data.length,33);assert.equal(data[7],0);assert.equal(data[32],2);
 const response=new Uint8Array(35);response.set(data);response.set([29,3],33);
 assert.deepEqual(parseBluetoothConfig(response),{name:'Highboy',maxPeers:2,...limits});
});
test('Bluetooth names are bounded by UTF-8 bytes and peer counts by firmware',()=>{
 assert.equal(encodeBluetoothConfig('é'.repeat(14),3,limits)[28],0);
 for(const name of ['', 'a'.repeat(30),'é'.repeat(15),'bad\0name'])assert.throws(()=>encodeBluetoothConfig(name,1,limits));
 for(const peers of [0,4,1.5,NaN])assert.throws(()=>encodeBluetoothConfig('Highboy',peers,limits));
});
test('malformed Bluetooth settings cannot enable editing',()=>{
 for(const data of [new Uint8Array(34),new Uint8Array(36),new Uint8Array(35)])assert.throws(()=>parseBluetoothConfig(data));
 const data=new Uint8Array(35);data.set(encodeBluetoothConfig('Highboy',2,limits));data.set([29,1],33);
 assert.throws(()=>parseBluetoothConfig(data));data[34]=3;data[33]=32;assert.throws(()=>parseBluetoothConfig(data));
});
