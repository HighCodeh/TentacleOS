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
import {navigation} from '../src/catalog.mjs';

const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const extract=(from,to)=>source.slice(source.indexOf(from),source.indexOf(to,source.indexOf(from)));
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(){
 const nodes=new Map(),calls=[];let handler;
 const $=id=>{if(!nodes.has(id))nodes.set(id,{value:'0',innerHTML:''});return nodes.get(id);};
 const category={dataset:{page:'usb'},classList:{toggle(_,value){this.selected=value;}}};
 const ctx=vm.createContext({$,navigation,page:'usb',connectionEpoch:1,navigationSequence:0,busy:false,refreshTask:null,
  icon:()=>'',keyboardLayouts:[],DataView,link:{connected:false,command:async(category,op)=>{calls.push([category,op]);return new Uint8Array(6);}},
  run:async work=>work(),leavePage:async()=>{},notify(){},document:{querySelectorAll:()=>[category],addEventListener:(_,fn)=>handler=fn}});
 vm.runInContext(extract('function panel(','function applyState(){')+
  extract('function renderHID(){','\nlet heldTX=')+
  extract("document.addEventListener('click',event=>{","window.addEventListener('pagehide'"),ctx);
 ctx.render();
 return {ctx,$,nodes,calls,category,click:page=>handler({target:{closest:()=>({dataset:{page}})}})};
}
test('HID opens passively with BadUSB and Authentication and no execution controls',()=>{
 const f=fixture();f.ctx.link.connected=true;f.ctx.render();
 assert.equal(f.$('#page-title').textContent,'HID');assert.ok(f.category.classList.selected);
 const html=f.$('#content').innerHTML;assert.match(html,/data-page="badusb"[^>]*>BadUSB/);
 assert.equal((html.match(/<button /g)||[]).length,2);assert.match(html,/id="authenticator-open">Authentication/);assert.doesNotMatch(html,/script-form|script-stop/);
 assert.deepEqual(f.calls,[]);
});
test('Authentication returns from Date & time repeatedly without leaving HID',async()=>{
 const f=fixture();f.ctx.link.connected=true;let opens=0,clocks=0;
 f.ctx.runInteractive=async work=>work();f.ctx.showAuthenticator=async()=>++opens<3?'time':undefined;
 f.ctx.showClock=async()=>{clocks++;};
 await f.$('#authenticator-open').onclick();assert.equal(opens,3);assert.equal(clocks,2);assert.equal(f.ctx.page,'usb');
});
for(const retire of ['disconnect','reconnect','replacement'])test('Date & time shortcut retires its HID origin on '+retire,async()=>{
 const f=fixture();f.ctx.link.connected=true;let opens=0,release;
 f.ctx.runInteractive=async work=>work();f.ctx.showAuthenticator=async()=>{opens++;return 'time';};
 f.ctx.showClock=()=>new Promise(resolve=>release=resolve);
 const work=f.$('#authenticator-open').onclick();await turn();
 if(retire==='disconnect')f.ctx.link.connected=false;
 if(retire==='reconnect')f.ctx.connectionEpoch++;
 if(retire==='replacement')f.nodes.set('#authenticator-open',{});
 release();await work;assert.equal(opens,1);
});
test('HID → BadUSB → HID keeps the category selected and exposes parent navigation',async()=>{
 const f=fixture();f.click('badusb');await turn();
 assert.equal(f.ctx.page,'badusb');assert.equal(f.$('#page-title').textContent,'BadUSB');
 assert.equal(f.$('#page-subtitle').textContent,'HID / BadUSB');assert.ok(f.category.classList.selected);
 assert.match(f.$('#content').innerHTML,/data-page="usb">← HID/);assert.match(f.$('#content').innerHTML,/script-form/);
 assert.deepEqual(f.calls,[]);f.click('usb');await turn();assert.equal(f.ctx.page,'usb');
 assert.doesNotMatch(f.$('#content').innerHTML,/script-form/);
});
test('return to HID retires an in-flight BadUSB status without updating its old controls',async()=>{
 const f=fixture();f.ctx.page='badusb';f.ctx.render();f.ctx.link.connected=true;
 let finish;f.ctx.link.command=()=>new Promise(resolve=>finish=resolve);
 const status=f.ctx.readScriptStatus(),old=f.$('#script-status');
 f.click('usb');await turn();finish(Uint8Array.of(1));await status;
 assert.equal(f.ctx.page,'usb');assert.equal(old.textContent,undefined);assert.doesNotMatch(f.$('#content').innerHTML,/script-form/);
});
for(const destination of ['usb','badusb'])test(`HID navigation respects foreground ownership: ${destination}`,async()=>{
 const f=fixture();f.ctx.page=destination==='usb'?'badusb':'usb';f.ctx.render();
 const original=f.ctx.page;f.ctx.busy=true;f.click(destination);await turn();assert.equal(f.ctx.page,original);
});
