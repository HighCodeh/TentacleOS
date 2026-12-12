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
import {readFile,readdir} from 'node:fs/promises';

const source=new URL('../src/',import.meta.url);
test('embedded UI markup works without inline style or script CSP exemptions',async()=>{
 const server=await readFile(new URL('../../../Service/host_link/host_web.c',import.meta.url),'utf8');
 assert.match(server,/script-src 'self'; style-src 'self';/);
 assert.doesNotMatch(server,/'unsafe-inline'|'unsafe-eval'/);
 for(const name of await readdir(source)){
  if(!/\.(mjs|html)$/.test(name))continue;
  const code=await readFile(new URL(name,source),'utf8');
  assert.doesNotMatch(code,/<[a-z][^>]*\sstyle\s*=/i,`${name}: use the served stylesheet instead of an inline style attribute`);
  assert.doesNotMatch(code,/<[a-z][^>]*\son(?:click|load|error|submit)\s*=/i,`${name}: attach event handlers from JavaScript`);
 }
});
