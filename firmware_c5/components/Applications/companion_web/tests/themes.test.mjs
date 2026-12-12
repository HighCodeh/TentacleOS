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
import {builtinThemes,encodeTheme,themeFromPath,applyTheme} from '../src/themes.mjs';
test('WebUI built-in themes match the native catalog',()=>{
 const source=readFileSync(new URL('../../../../../firmware_p4/components/Applications/ui/ui_theme.c',import.meta.url),'utf8');
 const names=[...source.match(/const char \*theme_names\[\] = \{([^}]+)\}/)[1].matchAll(/"([^"]+)"/g)].map(match=>match[1]);
 assert.deepEqual(builtinThemes.map(([name])=>name),names);
});
test('SD themes select the native directory name with bounded UTF-8',()=>{
 assert.equal(themeFromPath('/sdcard/themes/My theme/theme.conf'),'My theme');
 assert.equal(themeFromPath('/sdcard/themes/Cyber/theme.json'),'Cyber');
 for(const path of ['/assets/theme.conf','/sdcard/themes/foo.conf','/sdcard/themes/a/icons/theme.json','/sdcard/themes/../theme.json'])assert.throws(()=>themeFromPath(path));
 for(const name of ['', '../a','a/b','a\\b','a\0b','é'.repeat(16)])assert.throws(()=>encodeTheme(name));
 assert.equal(encodeTheme('é'.repeat(15)).length,30);
});

test('theme application waits for checked persistence without submitting twice',async()=>{
 const calls=[];let polls=0;const ticket=Uint8Array.of(9,0,0,0);
 await applyTheme({command:async(cat,op,data)=>{calls.push(op);assert.equal(cat,0);if(op===0x4c)return ticket;assert.deepEqual(data,ticket);return Uint8Array.of(polls++?0:1,0,0,0,0);}},'default',{wait:async()=>{}});
 assert.deepEqual(calls,[0x4c,0x64,0x64]);
});
test('theme application exposes save errors, malformed replies and pending timeout',async()=>{
 const ticket=Uint8Array.of(1,0,0,0);
 for(const status of [Uint8Array.of(0,1,0,0,0),new Uint8Array(4),Uint8Array.of(2,0,0,0,0)]){
  await assert.rejects(applyTheme({command:async(cat,op)=>op===0x4c?ticket:status},'default'));
 }
 await assert.rejects(applyTheme({command:async()=>new Uint8Array(4)},'default'),/ticket/);
 let clock=0,starts=0;
 await assert.rejects(applyTheme({command:async(cat,op)=>{if(op===0x4c){starts++;return ticket;}return Uint8Array.of(1,0,0,0,0);}},'default',{now:()=>clock,wait:async()=>{clock+=200;},timeout:200}),/still pending/);
 assert.equal(starts,1);
});
