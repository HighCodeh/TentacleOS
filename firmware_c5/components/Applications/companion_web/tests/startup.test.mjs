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
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';

test('complete browser bundle mounts the disconnected dashboard without network access',async()=>{
 const nodes=new Map(),listeners=new Map();
 function node(){
  return {focus(){this.focused=true;},getContext(){return {clearRect(){}};},addEventListener(){},style:{},dataset:{},children:[],classList:{toggle(){},add(){},remove(){}},
   append(...children){this.children.push(...children);},
   prepend(...children){this.children.unshift(...children);},
   replaceChildren(...children){this.children=children;},
   insertAdjacentHTML(position,value){const previous=this.innerHTML;this.innerHTML=value;this.markup=previous+value;},
   set innerHTML(value){
    this.markup=value;
    for(const match of value.matchAll(/id="([^"]+)"/g))nodes.set('#'+match[1],node());
    for(const match of value.matchAll(/class="([^"]+)"/g))for(const name of match[1].split(/\s+/))nodes.set('.'+name,node());
   },get innerHTML(){return this.markup||'';}};
 }
 nodes.set('#app',node());
 const document={querySelector:selector=>nodes.get(selector)||null,
  querySelectorAll:()=>[],createElement:node,
  addEventListener:(name,callback)=>listeners.set(name,callback)};
 const output=await build({entryPoints:[fileURLToPath(new URL('../src/app.mjs',import.meta.url))],
  bundle:true,write:false,minify:true,format:'esm',target:['es2022'],platform:'browser'});
 const context=vm.createContext({document,window:{addEventListener(){}},
  EventTarget,Event,CustomEvent,TextEncoder,TextDecoder,URLSearchParams,AbortController,
  location:{hash:'',pathname:'/'},history:{replaceState(){}},
  setTimeout,clearTimeout,setInterval,clearInterval,
  fetch:()=>{throw Error('Disconnected startup must not contact a server');}});
 vm.runInContext(output.outputFiles[0].text,context,{timeout:5000});
 assert.match(nodes.get('#app').innerHTML,/COMPANION \/ WEB/);
 assert.equal(nodes.get('#page-title').textContent,'Dashboard');
 assert.equal(nodes.get('#pair-dialog').hidden,false);
 assert.equal(nodes.get('#pair-user').focused,true);
 assert.equal(nodes.get('#detail-connection').textContent,'Not connected');
 assert.match(nodes.get('#content').innerHTML,/Quick actions/);
 assert.equal(typeof nodes.get('#connect').onclick,'function');
 assert.equal(typeof listeners.get('click'),'function');
 listeners.get('click')({target:{closest:()=>({dataset:{page:'wifi'}})}});
 await new Promise(resolve=>setImmediate(resolve));
 assert.equal(nodes.get('#page-title').textContent,'Wi-Fi');
 for(const control of ['#wifi-identity','#wifi-hotspot-settings','#wifi-port-scanner',
  '#wifi-port-archives','#wifi-monitor','#wifi-sd-capture','#radio-scan']){
  assert.equal(typeof nodes.get(control).onclick,'function',control+' is wired after navigation');
 }
 assert.match(nodes.get('#content').innerHTML,/Connect to begin the survey\./);

 for(const [destination,label,control] of [['scripts','Scripts','#lua-run'],['player','Player','#player-play']]){
  listeners.get('click')({target:{closest:()=>({dataset:{page:destination}})}});
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(nodes.get('#page-title').textContent,label);
  assert.match(nodes.get('#content').innerHTML,/Connect to read/);
  assert.equal(typeof nodes.get(control).onclick,'function');
 }
 for(const [destination,label,control] of [
  ['settings','Configuration','#settings-retry'],
  ['bluetooth','Bluetooth','#radio-scan'],
  ['nfc','NFC','#nfc-read'],
  ['rfid','RFID','#lf-read'],
  ['infrared','Infrared','#ir-read'],
  ['subghz','Sub-GHz','#subghz-read'],
  ['screen','Remote screen','#screen-start'],
  ['update','Firmware update','#update-download']
 ]){
  listeners.get('click')({target:{closest:()=>({dataset:{page:destination}})}});
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(nodes.get('#page-title').textContent,label,destination);
  assert.equal(typeof nodes.get(control)?.onclick,'function',destination+' action is wired');
  if(destination==='settings'){
   assert.match(nodes.get('#content').innerHTML,/id="brightness" disabled><option value="" disabled selected>Connect to read/);
   assert.equal(nodes.get('#brightness-value').textContent,undefined);
   for(const id of ['rotation','screen-timeout','charge-limit'])assert.ok(nodes.get('#content').innerHTML.includes('<select id="'+id+'" disabled><option value="" disabled selected>Connect to read</option>'));
  }
  if(destination==='screen')assert.equal(nodes.get('#screen-start').disabled,true);
 }

});
