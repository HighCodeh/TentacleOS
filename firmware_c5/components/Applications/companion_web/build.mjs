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

import { build } from 'esbuild';
import { readFile, writeFile, mkdir, readdir } from 'node:fs/promises';
import { gzipSync } from 'node:zlib';
import { createHash } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const root=path.dirname(fileURLToPath(import.meta.url));
const output=path.join(root,'bundle');
await mkdir(output,{recursive:true});
const generator=await readFile(fileURLToPath(import.meta.url),'utf8');
const license=generator.slice(0,generator.indexOf('\n\nimport '));
const bundle=await build({entryPoints:[path.join(root,'src/app.mjs')],bundle:true,write:false,
  minify:true,format:'esm',target:['es2022'],legalComments:'inline',banner:{js:license}});
const sources={};
for(const name of [...(await readdir(path.join(root,'src'))).map(name=>'src/'+name),'package.json','package-lock.json','build.mjs'])
  sources[name]=createHash('sha256').update(await readFile(path.join(root,name))).digest('hex');
const outputs={};
for(const [name,data] of [['companion.html.gz',await readFile(path.join(root,'src/index.html'))],
  ['companion.css.gz',await readFile(path.join(root,'src/app.css'))],['companion.js.gz',bundle.outputFiles[0].contents]]){
  const compressed=gzipSync(data,{level:9});
  await writeFile(path.join(output,name),compressed);
  await writeFile(path.join(output,name+'.license'),license+'\n');
  outputs[name]=createHash('sha256').update(compressed).digest('hex');
}
let notices=license+'\n';
for(const dependency of ['@noble/curves','@noble/hashes']){
  notices+='\n'+dependency+'\n'+await readFile(path.join(root,'node_modules',dependency,'LICENSE'),'utf8');
}
await writeFile(path.join(output,'THIRD_PARTY_NOTICES.txt'),notices);
await writeFile(path.join(output,'manifest.json'),JSON.stringify({sources,outputs},null,2)+'\n');
for(const name of [...Object.keys(outputs),'manifest.json'])
  await writeFile(path.join(output,name+'.license'),license+'\n');
console.log('Companion assets generated:',Object.keys(outputs).join(', '));
