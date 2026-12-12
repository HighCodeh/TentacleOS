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

const css=readFileSync(new URL('../src/app.css',import.meta.url),'utf8');
const palettes=[...css.matchAll(/:root\{([^}]+)\}/g)].map(match=>Object.fromEntries(
 [...match[1].matchAll(/--([a-z-]+):([^;]+);?/g)].map(value=>[value[1],value[2]]))).filter(palette=>Object.keys(palette).length);
function luminance(hex){
 const channels=hex.slice(1).match(/../g).map(value=>parseInt(value,16)/255)
  .map(value=>value<=0.04045?value/12.92:((value+0.055)/1.055)**2.4);
 return channels[0]*0.2126+channels[1]*0.7152+channels[2]*0.0722;
}
function contrast(a,b){const values=[luminance(a),luminance(b)].sort((a,b)=>b-a);return (values[0]+0.05)/(values[1]+0.05);}
test('all semantic CSS colors resolve in both browser appearances',()=>{
 assert.equal(palettes.length,2);
 assert.match(css,/@media\(prefers-color-scheme:light\)/);
 for(const [index,overrides] of palettes.entries()){
  const palette={...palettes[0],...overrides};
  for(const [,token] of css.matchAll(/var\(--([a-z-]+)\)/g))assert.ok(palette[token],`${index}: ${token}`);
 }
});
for(const [index,overrides] of palettes.entries())test(`appearance ${index} keeps readable text and status colors`,()=>{
 const p={...palettes[0],...overrides};
 for(const background of ['page','panel','panel-top','panel-bottom','canvas','input','button','dialog-top','dialog-bottom','toast']){
  for(const foreground of ['text','muted','accent','good','bad']){
   assert.ok(contrast(p[foreground],p[background])>=4.5,`${foreground} on ${background}: ${contrast(p[foreground],p[background]).toFixed(2)}`);
  }
 }
 for(const background of ['primary','primary-hover'])assert.ok(contrast('#ffffff',p[background])>=4.5,`primary label on ${background}`);
});
