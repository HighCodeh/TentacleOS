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
import {parseWifi, parseBluetooth, parseBluetoothIdentity} from '../src/radios.mjs';
test('decodes packed Wi-Fi details, WPA3, WPS and signed RSSI',()=>{
 const data=new Uint8Array(49);data.set([0,1,2,3,4,5]);data[6]=216;data[7]=157;data[9]=6;data[12]=40;data.set(new TextEncoder().encode('Test AP'),16);
 assert.deepEqual(parseWifi(data),['Test AP · 00:01:02:03:04:05','-40 dBm','157','WPA3-PSK','Wi-Fi 6 · WPS · 5 GHz']);
 assert.throws(()=>parseWifi(data.slice(1)),/format/);
});
test('decodes C5 BLE scan layout and rejects incomplete records',()=>{
 const data=new Uint8Array(172);data.set(new TextEncoder().encode('Sensor'));data.set(new TextEncoder().encode('180f'),32);data.set([1,2,3,4,5,6],160);data[166]=1;new DataView(data.buffer).setInt32(168,-65,true);
 const original=data.slice();
 assert.deepEqual(parseBluetooth(data),['Sensor · 06:05:04:03:02:01','-65 dBm','Random','180f']);
 assert.deepEqual(data,original,'display decoding must preserve the address used by device actions');
 assert.throws(()=>parseBluetooth(data.slice(0,171)),/format/);
});

test('Bluetooth identity reports real stack state, peer count and packed offsets',()=>{
 const bytes=Uint8Array.of(99,1,2,3,4,5,6,1,1,2,1,99);
 const original=bytes.slice();
 assert.deepEqual(parseBluetoothIdentity(bytes.subarray(1,11)),{mac:'06:05:04:03:02:01',running:true,initialized:true,connections:258});
 assert.deepEqual(bytes,original);
 const stopped=new Uint8Array(10);
 assert.deepEqual(parseBluetoothIdentity(stopped),{mac:'00:00:00:00:00:00',running:false,initialized:false,connections:0});
 for(const size of [0,9,11])assert.throws(()=>parseBluetoothIdentity(new Uint8Array(size)),/identity/);
 stopped[6]=1;assert.throws(()=>parseBluetoothIdentity(stopped),/identity/);
 stopped[6]=0;stopped[7]=2;assert.throws(()=>parseBluetoothIdentity(stopped),/identity/);
});
