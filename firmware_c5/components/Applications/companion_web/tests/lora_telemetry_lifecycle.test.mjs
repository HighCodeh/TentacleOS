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
import {parseLoRaTelemetry} from '../src/lora.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const start=source.indexOf("  $('#lora-telemetry-refresh').onclick="),end=source.indexOf('  const positionPanel=',start);
for(const outcome of ['success','error'])for(const retirement of ['none','reconnect','disconnect','navigation','replacement'])test(`LoRa telemetry ${outcome} after ${retirement}`,async()=>{
 const button={disabled:false},message={isConnected:true,textContent:'before'},list={children:[],replaceChildren(){this.children=[];},append(...items){this.children.push(...items);}};
 const nodes=new Map([['#lora-telemetry-refresh',button],['#lora-telemetry-status',message],['#lora-telemetry',list]]);
 let resolve,reject,parsed=0;
 const context=vm.createContext({connectionEpoch:1,page:'lora',$:id=>nodes.get(id),run:work=>work(),
  document:{createElement:()=>({})},parseLoRaTelemetry:bytes=>{parsed++;return parseLoRaTelemetry(bytes);},
  link:{connected:true,command:async(group,op)=>{assert.equal(group,14);assert.equal(op,0x18);return new Promise((yes,no)=>{resolve=yes;reject=no;});}}});
 vm.runInContext(source.slice(start,end),context);const pending=button.onclick();
 assert.equal(button.disabled,true);assert.match(message.textContent,/Reading/);
 if(retirement==='reconnect')context.connectionEpoch++;
 if(retirement==='disconnect')context.link.connected=false;
 if(retirement==='navigation')context.page='wifi';
 if(retirement==='replacement')nodes.set('#lora-telemetry-status',{isConnected:true,textContent:'new'});
 if(outcome==='error')reject(Error('timeout'));else{const data=new Uint8Array(10);data[0]=1;data[1]=7;resolve(data);}
 if(outcome==='error'&&retirement==='none')await assert.rejects(pending,/timeout/);else await pending;
 if(retirement!=='none'){assert.equal(parsed,0);assert.equal(list.children.length,0);assert.match(message.textContent,/Reading/);return;}
 assert.equal(button.disabled,false);
 if(outcome==='error'){assert.equal(message.textContent,'timeout');assert.equal(list.children.length,0);}
 else{assert.equal(list.children.length,8);assert.equal(list.children[1].textContent,'0 dBm');assert.match(message.textContent,/Snapshot/);}
});
