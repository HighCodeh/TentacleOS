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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
function fixture(){
 const node=()=>({children:[],replaceChildren(...items){this.children=items;},append(...items){this.children.push(...items);}});
 const nodes=new Map(['#diag-values','#diag-history','#diag-boot','#diag-crash'].map(key=>[key,node()]));
 let failure=0;
 class History{add(){}render(element){element.replaceChildren({textContent:'history'});}}
 const ctx=vm.createContext({page:'dev',connectionEpoch:1,link:{connected:true,command:async(_cat,op)=>{if(op===failure)throw Error('Unavailable');return new Uint8Array();}}, $:key=>nodes.get(key),document:{createElement:node},DiagnosticHistory:History,diagnosticHistory:new History(),parseDiagnostics:()=>({uptime:60,internalFree:90000,internalLargest:80000,internalMinimum:70000,psramFree:100,psramLargest:100,psramMinimum:100,dmaFree:100,dieTemperature:30,c5Alive:true,requiredOk:true}),parseBootMap:()=>[{name:'SD',required:true,error:0}],parseLastCrash:()=>({reason:'Normal',pc:0,mcause:0,mtval:0,ra:0,sp:0}),readDeveloperBattery:async()=>{}});
 vm.runInContext(source.slice(source.indexOf('function diagnosticRows('),source.indexOf('async function readDeveloperBattery(')),ctx);
 return {ctx,nodes,fail:op=>failure=op};
}
test('diagnostic refresh failure replaces previously valid values',async()=>{
 const f=fixture();await f.ctx.readDiagnostics();assert(f.nodes.get('#diag-values').children.length>1);
 f.fail(0x61);await assert.rejects(f.ctx.readDiagnostics(),/Unavailable/);
 const rows=f.nodes.get('#diag-values').children;assert.equal(rows.length,1);assert.match(rows[0].children[1].textContent,/Diagnostics unavailable/);
});
for(const op of [0x62,0x63])test('boot refresh failure clears previous boot/crash details '+op,async()=>{
 const f=fixture();await f.ctx.loadDeveloper();assert(f.nodes.get('#diag-crash').children.length>1);
 f.fail(op);await assert.rejects(f.ctx.loadDeveloper(),/Unavailable/);
 assert.match(f.nodes.get('#diag-boot').children[0].children[0].textContent,/Boot data unavailable/);
 assert.equal(f.nodes.get('#diag-crash').children.length,1);assert.match(f.nodes.get('#diag-crash').children[0].children[1].textContent,/Reset data unavailable/);
});
