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
import {parseChargeLimits,encodeChargeLimit} from '../src/charge_limits.mjs';
test('Charge controls use only firmware options and exact little-endian values',()=>{
 const values=[900,300,500,600,700,900],data=new Uint8Array(values.length*2),view=new DataView(data.buffer);
 values.forEach((value,index)=>view.setUint16(index*2,value,true));
 const parsed=parseChargeLimits(data);assert.equal(parsed.selected,900);assert.deepEqual(parsed.options,values.slice(1));
 for(const value of parsed.options)assert.equal(new DataView(encodeChargeLimit(value,parsed.options).buffer).getUint16(0,true),value);
 for(const value of [0,1000,NaN,Infinity,300.5])assert.throws(()=>encodeChargeLimit(value,parsed.options));
 for(const length of [0,1,2,3,5,11])assert.throws(()=>parseChargeLimits(data.slice(0,length)));
 view.setUint16(0,400,true);assert.throws(()=>parseChargeLimits(data));view.setUint16(0,900,true);view.setUint16(2,0,true);assert.throws(()=>parseChargeLimits(data));view.setUint16(2,500,true);assert.throws(()=>parseChargeLimits(data));
});
