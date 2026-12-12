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
const code=source.slice(source.indexOf('async function showSavedNetworks(){'),source.indexOf('function startSurvey('));
for(const retirement of ['none','close','navigation','reconnect','disconnect','rows'])test(`saved network confirmation: ${retirement}`,async()=>{
 class Element extends EventTarget{
  constructor(){super();this.children=[];this.nodes=new Map();this.open=false;}
  querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
  append(...items){this.children.push(...items);}
  replaceChildren(){this.children=[];}
  showModal(){this.open=true;}
  close(){this.open=false;this.dispatchEvent(new Event('close'));}
  remove(){}
 }
 const body=new Element(),link=new EventTarget();link.connected=true;
 let pending,release,writes=0;
 const context=vm.createContext({page:'wifi',connectionEpoch:1,busy:false,link,
 document:{body,createElement:()=>new Element()},run:fn=>pending=fn(),runInteractive:fn=>pending=fn(),
 listSavedNetworks:async()=>({names:['network'],more:false}),
 forgetSavedNetwork:async()=>writes++,record:()=>{},
 confirmAction:()=>new Promise(resolve=>release=resolve)});
 vm.runInContext(code,context);await context.showSavedNetworks();
 const dialog=body.children[0],list=dialog.querySelector('#saved-network-list');
 list.children[0].children[1].onclick();assert.equal(typeof release,'function');
 if(retirement==='close')dialog.close();
 if(retirement==='navigation')context.page='home';
 if(retirement==='reconnect')context.connectionEpoch++;
 if(retirement==='rows')list.replaceChildren();
 if(retirement==='disconnect'){link.connected=false;link.dispatchEvent(new Event('disconnected'));assert.equal(dialog.open,false);}
 release(true);await pending;assert.equal(writes,retirement==='none'?1:0);
});

const admissionCode=source.slice(source.indexOf('async function run(work, success)'),source.indexOf('const interactiveAction='));
for(const outcome of ['success','error','close','reconnect'])test(`saved networks initial read owns existing command admission: ${outcome}`,async()=>{
 class Element extends EventTarget{
  constructor(){super();this.children=[];this.nodes=new Map();this.open=false;this.textContent='';}
  querySelector(key){if(!this.nodes.has(key))this.nodes.set(key,new Element());return this.nodes.get(key);}
  append(...items){this.children.push(...items);}
  replaceChildren(){this.children=[];}
  showModal(){this.open=true;}
  close(){this.open=false;this.dispatchEvent(new Event('close'));}
  remove(){}
 }
 const body=new Element(),link=new EventTarget();link.connected=true;
 let resolve,reject,reads=0;const errors=[];
 const context=vm.createContext({page:'wifi',connectionEpoch:1,busy:false,link,
  document:{body,createElement:()=>new Element()},
  notify:message=>errors.push(message),record:()=>{},
  listSavedNetworks:()=>{reads++;return new Promise((yes,no)=>{resolve=yes;reject=no;});}
 });
 vm.runInContext(admissionCode+code,context);
 const initial=context.run(()=>context.showSavedNetworks());
 const dialog=body.children[0],status=dialog.querySelector('#saved-network-status');
 assert.equal(reads,1,'initial read must execute while caller owns the gate');
 assert.equal(context.busy,true);assert.equal(status.textContent,'Reading saved networks…');
 let competing=false;await context.run(()=>{competing=true;});assert.equal(competing,false);
 if(outcome==='close')dialog.close();
 if(outcome==='reconnect')context.connectionEpoch++;
 if(outcome==='error')reject(Error('Device read failed'));
 else resolve({names:['WXT-5G'],more:false});
 await initial;assert.equal(context.busy,false);
 if(outcome==='success'){
  assert.equal(dialog.querySelector('#saved-network-list').children[0].children[0].textContent,'WXT-5G');
  assert.equal(status.textContent,'Showing 1–1');
 }else if(outcome==='error')assert.equal(status.textContent,'Device read failed');
 else assert.equal(dialog.querySelector('#saved-network-list').children.length,0);
});
