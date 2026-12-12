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
const code=source.slice(source.indexOf('function appendSurveyRecord(job,data){'),source.indexOf('async function pollSurvey(job){'));
class Element{constructor(){this.children=[];this.isConnected=true;}append(...items){this.children.push(...items);}}
for(const action of [0,1])for(const stage of ['before','preparing','dialog'])for(const retire of ['navigation','reconnect','replacement']){
 test(`Bluetooth result ${action} retires at ${stage}/${retire}`,async()=>{
  const table=new Element();let currentTable=table,releasePrepare,releaseDialog,prepared=0,opened=0,writes=0;
  const context=vm.createContext({page:'bluetooth',connectionEpoch:0,link:{connected:true},
   document:{createElement:()=>new Element()},parseBluetooth:()=>['device'],run:fn=>fn(),
   $:id=>{if(id==='#survey-rows')return currentTable;writes++;return {};},
   prepareBluetoothTool:()=>{prepared++;return new Promise(done=>releasePrepare=done);},
   showGatt:()=>{opened++;return new Promise(done=>releaseDialog=done);},
   showTracker:()=>{opened++;return new Promise(done=>releaseDialog=done);}});
  vm.runInContext(code,context);context.appendSurveyRecord({wifi:false},new Uint8Array(172));
  const click=table.children[0].children.at(-1).children[action].onclick;
  const retireNow=()=>{if(retire==='navigation')context.page='home';if(retire==='reconnect')context.connectionEpoch++;if(retire==='replacement')currentTable=new Element();};
  if(stage==='before'){retireNow();await click();assert.equal(prepared,0);}
  else{const pending=click();if(stage==='preparing')retireNow();releasePrepare();await new Promise(done=>setImmediate(done));
   if(stage==='dialog'){assert.equal(opened,1);retireNow();releaseDialog();}
   await pending;assert.equal(opened,stage==='dialog'?1:0);
  }
  assert.equal(writes,0);
 });
}
for(const action of [0,1])test(`current Bluetooth result ${action} opens and restores discovery controls`,async()=>{
 const table=new Element(),scan={disabled:true},stop={disabled:false};let prepared=0,opened='';
 const context=vm.createContext({page:'bluetooth',connectionEpoch:0,link:{connected:true},
  document:{createElement:()=>new Element()},parseBluetooth:()=>['device'],run:fn=>fn(),
  $:id=>id==='#survey-rows'?table:id==='#radio-scan'?scan:stop,
  prepareBluetoothTool:async()=>{prepared++;},showGatt:async()=>{opened='gatt';},showTracker:async()=>{opened='tracker';}});
 vm.runInContext(code,context);context.appendSurveyRecord({wifi:false},new Uint8Array(172));
 await table.children[0].children.at(-1).children[action].onclick();
 assert.equal(prepared,1);assert.equal(opened,action?'tracker':'gatt');assert.equal(scan.disabled,false);assert.equal(stop.disabled,true);
});
