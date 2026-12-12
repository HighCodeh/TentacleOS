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
import {readFileSync} from 'node:fs';
import {frequencies,navigation,presets} from '../src/catalog.mjs';
test('frequency choices match the canonical firmware catalog',()=>{
 const source=readFileSync(new URL('../../../../../firmware_p4/components/Service/frequency_analyzer/include/frequency_catalog.h',import.meta.url),'utf8');
 const body=source.split('frequencies[] = {')[1].split('};')[0];
 assert.deepEqual(frequencies,Array.from(body.matchAll(/(\d+)U/g),match=>Number(match[1])));
 assert.ok(frequencies.includes(315000000));assert.ok(frequencies.includes(433920000));
 assert.equal(presets.find(([id])=>id===2)[1],'AM650');
});
test('Lua/JS and BadUSB are separate categories; no combined radio tools',()=>{
 assert.ok(navigation.some(([id,name])=>id==='scripts'&&name==='Scripts'));
 assert.ok(navigation.some(([id,name])=>id==='usb'&&name==='BadUSB'));
 assert.ok(!navigation.some(([id])=>id==='radio'));
 for(const id of ['nfc','rfid','infrared','subghz','lora'])assert.ok(navigation.some(([value])=>value===id));
});

test('browser tool categories follow native coverflow order with only requested exclusions',()=>{
 const source=readFileSync(new URL('../../../../../firmware_p4/components/Applications/ui/screens/menu/menu_ui.c',import.meta.url),'utf8');
 const body=source.split('static menu_ui_item_t s_menu_data[] = {')[1].split('};')[0];
 const normalize=name=>name.toUpperCase().replace(/[^A-Z0-9]/g,'');
 const native=Array.from(body.matchAll(/\{\s*"([^"\n]+)"\s*,\s*\{/g),match=>normalize(match[1])).filter(name=>!['APPS','GAMES'].includes(name));
 const browserOnly=new Set(['home','screen','terminal','scripts']);
 const tools=navigation.filter(([id])=>!browserOnly.has(id));
 assert.deepEqual(tools.map(([,name])=>normalize(name)),native);
 assert.equal(new Set(navigation.map(([id])=>id)).size,navigation.length);
 assert.ok(!navigation.some(([id,name])=>['apps','games','doom','gameboy'].includes(id)||['APPS','GAMES'].includes(normalize(name))));
});
