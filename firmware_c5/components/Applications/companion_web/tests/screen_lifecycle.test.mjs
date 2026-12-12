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
 const nodes=new Map(['content','screen-state','screen-start','screen-stop'].map(id=>['#'+id,{}]));
 const handlers={},requests=[];let pending,accepted=0;
 const link={connected:true,addEventListener:(name,cb)=>handlers[name]=cb,command:(cat,op)=>new Promise((resolve,reject)=>requests.push({cat,op,resolve,reject}))};
 const ctx=vm.createContext({link,page:'screen',$:id=>nodes.get(id),panel:()=>'',run:fn=>(pending=fn()),
  ScreenFrames:class{reset(){} accept(){accepted++;return null;}}});
 vm.runInContext(source.slice(source.indexOf('const screenFrames='),source.indexOf('let survey=')),ctx);
 ctx.renderScreen();
 return {ctx,nodes,handlers,requests,link,start:()=>{nodes.get('#screen-start').onclick();return pending;},accepted:()=>accepted};
}
for(const outcome of ['success','disconnect','replacement','timeout'])test('screen start handles '+outcome,async()=>{
 const f=fixture(),target=f.nodes.get('#screen-state'),pending=f.start();
 assert.equal(f.requests[0].op,1);assert.equal(f.nodes.get('#screen-stop').disabled,false);
 if(outcome==='disconnect'){f.link.connected=false;f.handlers.disconnected();}
 if(outcome==='replacement')f.nodes.set('#screen-state',{textContent:'new view'});
 if(outcome==='timeout'){f.requests[0].reject(Error('timeout'));await assert.rejects(pending,/timeout/);assert.match(target.textContent,/Stop to release/);}
 else{f.requests[0].resolve();await pending;}
 if(outcome==='success')assert.match(target.textContent,/Waiting for first frame/);
 if(outcome==='disconnect'){assert.match(target.textContent,/Disconnected/);assert.equal(vm.runInContext('screenRunning',f.ctx),false);}
 if(outcome==='replacement')assert.equal(f.nodes.get('#screen-state').textContent,'new view');
 if(outcome==='timeout'){
  const stop=f.ctx.stopScreen();assert.equal(f.requests[1].op,2);f.requests[1].resolve();await stop;
  assert.equal(vm.runInContext('screenRunning',f.ctx),false);assert.equal(target.textContent,'Stopped');
 }
});
test('screen ignores frames before start, after stop and after disconnect',async()=>{
 const f=fixture(),frame={detail:{category:7,op:4,payload:new Uint8Array()}};
 f.handlers.stream(frame);assert.equal(f.accepted(),0);
 const start=f.start();f.requests[0].resolve();await start;f.handlers.stream(frame);assert.equal(f.accepted(),1);
 const stop=f.ctx.stopScreen();f.requests[1].resolve();await stop;f.handlers.stream(frame);assert.equal(f.accepted(),1);
 const again=f.start();f.requests[2].resolve();await again;
 f.link.connected=false;f.handlers.disconnected();f.handlers.stream(frame);assert.equal(f.accepted(),1);
});
test('failed screen stop retains ownership and permits cleanup retry',async()=>{
 const f=fixture(),start=f.start();f.requests[0].resolve();await start;
 const stop=f.ctx.stopScreen();f.requests[1].reject(Error('busy'));await assert.rejects(stop,/busy/);
 assert.equal(vm.runInContext('screenRunning',f.ctx),true);assert.match(f.nodes.get('#screen-state').textContent,/Retry Stop/);
 const retry=f.ctx.stopScreen();f.requests[2].resolve();await retry;assert.equal(vm.runInContext('screenRunning',f.ctx),false);
});

for(const operation of ['start','stop'])for(const outcome of ['success','error'])test(`retired screen ${operation} ${outcome} cannot alter a restarted stream`,async()=>{
 const f=fixture();let pending,index;
 if(operation==='stop'){const start=f.start();f.requests[0].resolve();await start;pending=f.ctx.stopScreen();index=1;}
 else{pending=f.start();index=0;}
 f.link.connected=false;f.handlers.disconnected();f.link.connected=true;f.ctx.renderScreen();
 const restarted=f.start(),newRequest=f.requests.at(-1);newRequest.resolve();await restarted;
 const message=f.nodes.get('#screen-state').textContent;
 if(outcome==='error')f.requests[index].reject(Error('old timeout'));else f.requests[index].resolve();
 await pending;assert.equal(vm.runInContext('screenRunning',f.ctx),true);assert.equal(f.nodes.get('#screen-state').textContent,message);
});
