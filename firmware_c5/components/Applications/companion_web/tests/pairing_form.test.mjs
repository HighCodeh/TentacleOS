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
const code=source.slice(source.indexOf('let pairingAttempt=0;'),source.indexOf("link.addEventListener('connected'"));
function fixture(){
 const nodes=new Map(),requests=[],events=[];
 const node=id=>{if(!nodes.has(id))nodes.set(id,{hidden:false,disabled:false,value:'',focus(){}});return nodes.get(id);};
 const link={connected:false,close:async()=>{link.connected=false;},open:key=>new Promise((resolve,reject)=>requests.push({key,resolve:()=>{link.connected=true;resolve();},reject}))};
 const context=vm.createContext({$:node,link,webLoginKey:async(user,password)=>password,record:value=>events.push(value),refresh:async()=>events.push('refresh')});
 vm.runInContext(code,context);
 const submit=()=>node('#pair-form').onsubmit({preventDefault(){},submitter:null});
 return {node,link,requests,events,submit};
}
for(const outcome of ['resolve','reject'])test(`cancelled pairing ${outcome} cannot alter a new pending attempt`,async()=>{
 const f=fixture();f.node('#connect').onclick();f.node('#pair-key').value='old-key';const old=f.submit();await new Promise(resolve=>setImmediate(resolve));
 assert.equal(f.node('#pair-key').value,'');
 f.node('#pair-cancel').onclick();f.node('#connect').onclick();f.node('#pair-key').value='new-key';const next=f.submit();await new Promise(resolve=>setImmediate(resolve));
 if(outcome==='resolve')f.requests[0].resolve();else f.requests[0].reject(Error('Old pairing failure'));
 await old;assert.equal(f.node('#pair-dialog').hidden,false);assert.equal(f.node('#pair-error').hidden,true);
 assert.equal(f.node('#pair-form button[type="submit"]').disabled,true);assert.deepEqual(f.events,[]);
 f.requests[1].resolve();await next;assert.equal(f.node('#pair-dialog').hidden,true);assert.deepEqual(f.events,['Companion connected','refresh']);
});
test('current pairing error is visible and Enter submission can retry',async()=>{
 const f=fixture();f.node('#connect').onclick();f.node('#pair-key').value='invalid';const first=f.submit();
 await f.submit();assert.equal(f.requests.length,1);
 f.requests[0].reject(Error('Invalid key'));await first;
 assert.equal(f.node('#pair-error').textContent,'Invalid key');assert.equal(f.node('#pair-error').hidden,false);
 assert.equal(f.node('#pair-form button[type="submit"]').disabled,false);
 f.node('#pair-key').value='replacement';const next=f.submit();await new Promise(resolve=>setImmediate(resolve));assert.equal(f.node('#pair-error').hidden,true);
 f.requests[1].resolve();await next;assert.deepEqual(f.events,['Companion connected','refresh']);
});
test('cancelled pairing failure cannot reopen or populate the dismissed form',async()=>{
 const f=fixture();f.node('#connect').onclick();const pending=f.submit();await new Promise(resolve=>setImmediate(resolve));f.node('#pair-cancel').onclick();
 f.requests[0].reject(Error('Cancelled'));await pending;
 assert.equal(f.node('#pair-dialog').hidden,true);assert.equal(f.node('#pair-error').hidden,true);assert.deepEqual(f.events,[]);
});

test('cancel while password derivation is pending never starts a connection',async()=>{
 const f=fixture();f.node('#connect').onclick();const pending=f.submit();
 f.node('#pair-cancel').onclick();await pending;
 assert.equal(f.requests.length,0);assert.equal(f.node('#pair-dialog').hidden,true);
});
