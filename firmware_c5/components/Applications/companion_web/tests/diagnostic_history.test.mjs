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
import {DiagnosticHistory} from '../src/diagnostic_history.mjs';
test('memory history is bounded, replaces repeated uptime and resets after reboot',()=>{
 const history=new DiagnosticHistory();
 for(let uptime=0;uptime<100;uptime++)history.add({uptime,internalFree:1000,dmaFree:2000});
 assert.equal(history.samples.length,60);assert.equal(history.samples[0].uptime,40);
 history.add({uptime:99,internalFree:3000,dmaFree:2000});assert.equal(history.samples.length,60);assert.equal(history.samples.at(-1).internalFree,3000);
 history.add({uptime:0,internalFree:1000,dmaFree:2000});assert.equal(history.samples.length,1);
 assert.throws(()=>history.add({uptime:1,internalFree:NaN,dmaFree:2000}));assert.equal(history.samples.length,1);
});
