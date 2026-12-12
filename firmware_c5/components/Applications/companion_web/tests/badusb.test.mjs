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
import {keyboardLayouts,encodeBadUSBRun} from '../src/badusb.mjs';
import {readFileSync} from 'node:fs';
test('BadUSB exposes both native keyboard layouts and sends per-run options',()=>{
 const source=readFileSync(new URL('../../../../../firmware_p4/components/Applications/bad_usb/include/ducky_parser.h',import.meta.url),'utf8');
 assert.match(source,/DUCKY_LAYOUT_US = 0, DUCKY_LAYOUT_ABNT2, DUCKY_LAYOUT_COUNT/);
 assert.deepEqual(keyboardLayouts.map(([id])=>id),[0,1]);
 for(const target of [0,1])for(const layout of [0,1]){
  const data=encodeBadUSBRun('/sdcard/test.txt',target,layout);
  assert.deepEqual([...data.slice(0,2)],[target,layout]);
  assert.equal(new TextDecoder().decode(data.slice(2)),'/sdcard/test.txt');
 }
});
test('BadUSB run options reject invalid paths, oversized UTF-8 and unknown layouts',()=>{
 for(const path of ['/tmp/script','/sdcard/../script','/sdcard/a\0.txt','/assets/'+ 'é'.repeat(80)])assert.throws(()=>encodeBadUSBRun(path,0,0));
 for(const value of [-1,2,256,NaN,'1']){
  assert.throws(()=>encodeBadUSBRun('/sdcard/a',value,0));
  assert.throws(()=>encodeBadUSBRun('/sdcard/a',0,value));
 }
});
