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
import {appendFileSync,copyFileSync,cpSync,mkdtempSync,rmSync,writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawnSync} from 'node:child_process';

const root=fileURLToPath(new URL('..',import.meta.url));
function verify(directory){
 const result=spawnSync(process.env.PYTHON||'python3',[path.join(directory,'verify_bundle.py')],{encoding:'utf8',timeout:10000});
 assert.ifError(result.error);
 assert.equal(result.signal,null,'Bundle verification must finish before its deadline');
 return result;
}
function fixture(context){
 const directory=mkdtempSync(path.join(tmpdir(),'hb-companion-bundle-'));
 context.after(()=>rmSync(directory,{recursive:true,force:true}));
 for(const name of ['src','bundle'])cpSync(path.join(root,name),path.join(directory,name),{recursive:true});
 for(const name of ['verify_bundle.py','package.json','package-lock.json','build.mjs'])
  copyFileSync(path.join(root,name),path.join(directory,name));
 return directory;
}

test('committed Companion assets match the sources used by the WebUI tests',()=>{
 const result=verify(root);
 assert.equal(result.status,0,result.stdout+result.stderr);
 assert.match(result.stdout,/source and bundle hashes verified/);
});

for(const name of ['src/app.css','src/authenticator.mjs','build.mjs','package-lock.json']){
 test('firmware bundle verification rejects an unbundled change to '+name,context=>{
  const directory=fixture(context);
  appendFileSync(path.join(directory,name),'\n');
  const result=verify(directory);
  assert.notEqual(result.status,0);
  assert.ok(result.stderr.includes('Stale Companion bundle: '+name),result.stderr);
 });
}

test('firmware bundle verification detects a newly added source module',context=>{
 const directory=fixture(context);
 copyFileSync(path.join(directory,'src/authenticator.mjs'),path.join(directory,'src/new-module.mjs'));
 const result=verify(directory);
 assert.notEqual(result.status,0);
 assert.match(result.stderr,/source inventory changed/);
});

for(const name of ['companion.css.gz','companion.js.gz','companion.html.gz']){
 test('firmware bundle verification rejects altered '+name,context=>{
  const directory=fixture(context);
  writeFileSync(path.join(directory,'bundle',name),Buffer.from('damaged fixture'));
  const result=verify(directory);
  assert.notEqual(result.status,0);
  assert.ok(result.stderr.includes('Stale Companion bundle: '+name),result.stderr);
 });
}

test('firmware bundle verification fails when a packaged asset is missing',context=>{
 const directory=fixture(context);
 rmSync(path.join(directory,'bundle/companion.js.gz'));
 const result=verify(directory);
 assert.notEqual(result.status,0);
 assert.match(result.stderr,/companion\.js\.gz/);
});
