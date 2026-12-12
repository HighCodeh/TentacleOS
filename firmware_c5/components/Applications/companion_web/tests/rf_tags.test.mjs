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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
import {parseTag,parseAntennaStatus} from '../src/rf_tags.mjs';

test('LF identifiers preserve leading zeros and little-endian capture diagnostics',()=>{
 const storage=Uint8Array.of(99,1,0,0,0x12,0x34,0x56,1,0x34,0x12,99);
 const rows=Object.fromEntries(parseTag(0x13,storage.subarray(1,10)));
 assert.equal(rows.Identifier,'00 00 12 34 56');
 assert.equal(rows['Samples used'],'4660');assert.equal(rows['Signal polarity'],'Inverted');
 assert.equal(parseTag(0x13,Uint8Array.of(0)),null);
 for(const input of [[],[1],[0,0],[1,0,0,0,0,0,2,0,0]])assert.throws(()=>parseTag(0x13,Uint8Array.from(input)));
});
test('NFC displays technology metadata without treating a PUPI as permanent UID',()=>{
 const data=new Uint8Array(17);data[0]=1;data[1]=1;data[2]=3;data[3]=4;data[4]=0x12;
 const rows=Object.fromEntries(parseTag(0x12,data));
 assert.equal(rows.Protocol,'ISO-DEP B');assert.equal(rows.PUPI,'12 00 00 00');
 assert.match(rows['Identifier lifetime'],/change/);assert.equal(rows.ATQA,undefined);
 data[1]=0;data[2]=255;data[14]=4;data[16]=0x20;
 const typeA=Object.fromEntries(parseTag(0x12,data));
 assert.equal(typeA.ATQA,'04 00');assert.equal(typeA.SAK,'20');assert.equal(typeA.Protocol,'Unknown (255)');
 data[3]=11;assert.throws(()=>parseTag(0x12,data));
});
test('antenna state validates pending flag and native stage',()=>{
 assert.deepEqual(parseAntennaStatus(Uint8Array.of(1,2)),{pending:true,stage:'NFC'});
 for(const input of [[],[0],[2,0],[0,3],[0,0,0]])assert.throws(()=>parseAntennaStatus(Uint8Array.from(input)));
});
test('RF controls recover only the selected category and render read metadata',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const begin=source.indexOf("  if(page==='nfc'||page==='rfid'){");
 const code=source.slice(begin,source.indexOf("  if($('#subghz-read'))",begin));
 const elements=new Map(),calls=[],rendered=[];
 const $=key=>{if(!elements.has(key))elements.set(key,{insertAdjacentHTML(){}});return elements.get(key);};
 const context=vm.createContext({$,connectionEpoch:1,page:'rfid',Uint8Array,Number,parseTag,parseAntennaStatus,
  document:{querySelector:()=>({insertAdjacentHTML(){}})},panel:()=>'',runInteractive:fn=>fn(),stopRadio:async()=>{},radioResult:()=>{},renderTag:(_,rows)=>rendered.push(rows),
  link:{connected:true,command:async(cat,op,data)=>{calls.push([cat,op,data]);return op===3?Uint8Array.of(0,0):op===1?Uint8Array.of(1,0,0,1,2,3,0,4,0):new Uint8Array();}}});
 vm.runInContext(code,context);
 await $('#rf-recover').onclick();assert.deepEqual(calls.map(c=>c.slice(0,2)),[[0x13,2],[0x13,3]]);
 assert.match($('#rf-state').textContent,/Idle/);
 await $('#lf-read').onclick();assert.deepEqual(Array.from(calls[2][2]),[244,1]);
 assert.equal(Object.fromEntries(rendered.at(-1)).Identifier,'00 00 01 02 03');
 assert.equal($('#radio-stop').hidden,true);
});
