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


import assert from 'node:assert/strict';
export function batteryTerminalEvidence(log){
 const p4=log.lines.filter(line=>line.startsWith('[P4] '));
 const markers=[/^\[P4\] \s*Battery \/ system\s*$/, /^\[P4\] \s*VBAT\s*:/, /^\[P4\] \s*Faults\s*$/];
 const positions=markers.map(pattern=>p4.findIndex(line=>pattern.test(line)));
 assert(positions.every(index=>index>=0),'Battery console section/voltage/fault lines missing or joined');
 assert(positions[0]<positions[1]&&positions[1]<positions[2],'Battery console lines out of order');
 let profileLines=0;
 for(const line of p4){
  const count=(line.match(/BATTERY_PROFILE:/g)||[]).length;
  assert(count<=1,'Multiple BATTERY_PROFILE events concatenated on one terminal line');
  if(count)profileLines++;
 }
 assert(profileLines>0,'No BATTERY_PROFILE event received');
 return {lines:log.lines.length,p4Lines:p4.length,profileLines};
}
