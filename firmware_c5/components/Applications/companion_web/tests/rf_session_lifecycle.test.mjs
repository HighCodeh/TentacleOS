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
import {createInteractiveAction} from '../src/interactive_action.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
function admissionFixture(page){
 const nodes=new Map(),events=[];
 const $=id=>{if(!nodes.has(id))nodes.set(id,{value:'0',firstElementChild:{},insertAdjacentHTML(){}});return nodes.get(id);};
 const ctx=vm.createContext({$,page,createInteractiveAction,busy:false,refreshTask:null,navigationSequence:0,connectionEpoch:1,
  Uint8Array,Number,panel:()=>'',stopRadio:async()=>{},record(){},notify:message=>events.push(['notice',message]),
  document:{querySelector:()=>({insertAdjacentHTML(){}})},radioResult(){},renderTag(){},
  parseAntennaStatus:()=>({stage:'Idle',pending:false}),
  showNfcConfig:async()=>events.push(['dialog']),
  link:{connected:true,command:async(category,op)=>{events.push(['command',category,op]);return new Uint8Array();}}});
 const start=source.indexOf("  if(page==='nfc'||page==='rfid'){");
 vm.runInContext(source.slice(source.indexOf('async function run(work, success) {'),source.indexOf('function panel('))+'\n'+
  source.slice(start,source.indexOf("  if($('#subghz-read'))",start)),ctx);
 return {ctx,$,events};
}
for(const [page,ids] of [
 ['nfc',['nfc-config','nfc-dictionary','nfc-p2p','nfc-classic','nfc-classic-write','nfc-protocol','nfc-create-t4',
  'nfc-apdu','nfc-emv','nfc-load-profile','nfc-library','nfc-archives','nfc-read','rf-status','rf-recover']],
 ['rfid',['rfid-native','rfid-refresh','rfid-save-read','rfid-add','lf-read','rf-status','rf-recover']]
])for(const id of ids)test(`RF ${page} ${id} explains foreground contention without deferred actions`,async()=>{
 const {ctx,$,events}=admissionFixture(page);let release;
 const foreground=ctx.run(()=>new Promise(resolve=>release=resolve));
 await $('#'+id).onclick();
 assert.deepEqual(events,[['notice','Highboy is finishing another request. Please try again in a moment.']]);
 release();await foreground;
 assert.equal(events.length,1);assert.equal(ctx.busy,false);
});
for(const retirement of ['none','navigation','connection','panel','disconnect'])test(`RF configuration waits for telemetry: ${retirement}`,async()=>{
 const {ctx,$,events}=admissionFixture('nfc');let release;
 ctx.refreshTask=ctx.run(()=>new Promise(resolve=>release=resolve));
 const click=$('#nfc-config').onclick();await new Promise(setImmediate);
 assert.deepEqual(events,[]);
 if(retirement==='navigation')ctx.navigationSequence++;
 if(retirement==='connection')ctx.connectionEpoch++;
 if(retirement==='panel')$('#content').firstElementChild={};
 if(retirement==='disconnect')ctx.link.connected=false;
 release();await click;
 assert.deepEqual(events,retirement==='none'?[['dialog']]:[]);assert.equal(ctx.busy,false);
});
for(const page of ['nfc','rfid'])for(const operation of ['read','status','recover'])for(const retirement of ['reconnect','disconnect','page','panel'])test(`RF ${page} ${operation}: ${retirement}`,async()=>{
 const nodes=new Map();const $=id=>{if(!nodes.has(id))nodes.set(id,{value:'0',insertAdjacentHTML(){}});return nodes.get(id);};
 let release,commands=0,parsed=0,reports=0,renders=0;
 const ctx=vm.createContext({$,page,connectionEpoch:1,Uint8Array,Number,panel:()=>'',runInteractive:fn=>fn(),stopRadio:async()=>{},
 document:{querySelector:()=>({insertAdjacentHTML(){}})},radioResult:()=>reports++,renderTag:()=>renders++,
 parseAntennaStatus:()=>{parsed++;return {stage:'Idle',pending:false};},parseTag:()=>{parsed++;return null;},parseIdentifiedNFC:()=>{parsed++;return null;},
 link:{connected:true,command:()=>{commands++;return new Promise(resolve=>release=resolve);}}});
 const start=source.indexOf("  if(page==='nfc'||page==='rfid'){");
 vm.runInContext(source.slice(start,source.indexOf("  if($('#subghz-read'))",start)),ctx);
 const id=operation==='read'?(page==='nfc'?'#nfc-read':'#lf-read'):operation==='status'?'#rf-status':'#rf-recover';
 const pending=$(id).onclick();await new Promise(setImmediate);assert.equal(commands,1);
 const initialRenders=renders;
 if(retirement==='reconnect')ctx.connectionEpoch++;
 if(retirement==='disconnect')ctx.link.connected=false;
 if(retirement==='page')ctx.page='home';
 if(retirement==='panel')nodes.set('#rf-state',{});
 release(new Uint8Array());await pending;
 assert.equal(commands,1);assert.equal(parsed,0);assert.equal(reports,0);assert.equal(renders,initialRenders);
});
