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
import {PlayerSequence} from '../src/player_sequence.mjs';
test('sequence distinguishes active, error, manual stop and natural end',()=>{
 const sequence=new PlayerSequence();const file={path:'/sdcard/a.wav'};
 sequence.arm(file,[file]);assert.equal(sequence.ended(true,0),null);
 const ended=sequence.ended(false,0);assert.equal(ended.file.path,file.path);assert.equal(sequence.ended(false,0),null);
 sequence.arm(file);sequence.cancel();assert.equal(sequence.ended(false,0),null);assert.equal(sequence.current(ended.epoch),false);
 sequence.arm(file);assert.equal(sequence.ended(false,1),null);assert.equal(sequence.ended(false,0),null);
});
test('sequence snapshots queue and invalidates old advancement on new play',()=>{
 const sequence=new PlayerSequence(),file={path:'/sdcard/a.wav'};sequence.arm(file,[file]);file.path='/sdcard/changed.wav';
 const ended=sequence.ended(false,0);assert.equal(ended.file.path,'/sdcard/a.wav');assert.equal(ended.tracks[0].path,'/sdcard/a.wav');sequence.arm(file);assert.equal(sequence.current(ended.epoch),false);
});
