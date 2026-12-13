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
import {TerminalLog} from '../../firmware_c5/components/Applications/companion_web/src/terminal_log.mjs';
import {batteryTerminalEvidence} from './webui_terminal_evidence.mjs';
const encoder=new TextEncoder();
function emit(log,source,text){const bytes=encoder.encode(text);for(let offset=0;offset<bytes.length;offset+=7){const part=bytes.slice(offset,offset+7),payload=new Uint8Array(part.length+2);payload[0]=source;payload.set(part,2);log.append(payload);}}
function fixture(separator='\n'){
 const log=new TerminalLog();
 emit(log,0,'I (1) BATTERY_PROFILE: Profile info'+separator);
 emit(log,1,'I (2) WiFi: background event\n');
 emit(log,0,'I (3) BATTERY_PROFILE: USB input'+separator);
 emit(log,0,'Battery / sys');emit(log,1,'I (4) Background: online\n');emit(log,0,'tem\r\n  VBAT     : 3900 mV\n  VSYS : 3920 mV\nFaults\n  Decode : none\n');
 return log;
}
test('fragmented console and interleaved C5 logs preserve battery layout through real TerminalLog',()=>{
 const log=fixture(),evidence=batteryTerminalEvidence(log);
 assert.equal(evidence.profileLines,2);assert.equal(evidence.lines,9);assert.equal(evidence.p4Lines,7);
 assert.deepEqual(Object.keys(evidence),['lines','p4Lines','profileLines']);
});
test('old missing event newline fails instead of being repaired by acceptance parsing',()=>{
 const log=fixture('');assert.throws(()=>batteryTerminalEvidence(log),/missing or joined/);
});
test('joined profile events fail even when remaining console headings arrive separately',()=>{
 const log=fixture();emit(log,0,'I (5) BATTERY_PROFILE: firstI (6) BATTERY_PROFILE: second\n');
 assert.throws(()=>batteryTerminalEvidence(log),/concatenated/);
});
test('generic battery text without actual separate sections is insufficient evidence',()=>{
 const log=new TerminalLog();emit(log,0,'I (1) BATTERY_PROFILE: Battery / system VBAT: Faults\n');
 assert.throws(()=>batteryTerminalEvidence(log),/missing or joined/);
});
