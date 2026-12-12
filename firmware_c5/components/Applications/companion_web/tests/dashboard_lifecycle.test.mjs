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
const code=source.slice(source.indexOf('async function refresh(){'),source.indexOf('function setConnected(){'));
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function fixture(){
 const calls=[];let resolve,reject;
 const state={battery:70,charging:true,p4:'old',c5:'old',wifi:'On',bluetooth:'On'};
 const ctx=vm.createContext({state,connectionEpoch:1,page:'other',busy:false,
  link:{connected:true,command:(_,op)=>{calls.push(op);return new Promise((done,fail)=>{resolve=done;reject=fail;});}},
  run:fn=>fn(),parseFirmwareState:()=>({battery:42,charging:false,p4:'new',c5:'new'}),
  applyState:()=>calls.push('render')});
 vm.runInContext(code,ctx);
 return {ctx,calls,state,reply:value=>resolve(value),fail:error=>reject(error),run:()=>vm.runInContext('refresh()',ctx)};
}
for(const stage of [0,1])for(const transition of ['disconnect','reconnect'])test(`dashboard discards ${transition} during response ${stage}`,async()=>{
 const f=fixture(),pending=f.run();
 if(stage){f.reply(new Uint8Array());await turn();}
 f.ctx.connectionEpoch++;
 f.ctx.link.connected=transition==='reconnect';
 vm.runInContext('resetDeviceState()',f.ctx);
 f.reply(Uint8Array.of(1,1,1,0));await pending;
 assert.equal(f.state.battery,null);assert.equal(f.state.wifi,'—');assert.equal(f.state.p4,'—');
 assert.deepEqual(f.calls,stage?[0x46,2]:[0x46]);
});
test('dashboard publishes firmware and radio state from the same current refresh',async()=>{
 const f=fixture(),pending=f.run();f.reply(new Uint8Array());await turn();
 assert.equal(f.state.battery,70);
 f.reply(Uint8Array.of(1,1,0,0));await pending;
 assert.equal(f.state.battery,42);assert.equal(f.state.p4,'new');assert.equal(f.state.wifi,'Connected');assert.equal(f.state.bluetooth,'Off');
 assert.deepEqual(f.calls,[0x46,2,'render']);
});
test('malformed radio reply does not publish a partial firmware snapshot',async()=>{
 const f=fixture(),pending=f.run();f.reply(new Uint8Array());await turn();f.reply(new Uint8Array());
 await assert.rejects(pending,/Invalid radio status/);assert.equal(f.state.battery,null);assert.equal(f.state.p4,'—');assert.equal(f.state.wifi,'Unavailable');assert.equal(f.state.bluetooth,'Unavailable');
});
test('both session lifecycle handlers invalidate device state before rendering',()=>{
 for(const name of ['connected','disconnected']){
  const start=source.indexOf("link.addEventListener('"+name+"',");
  const handler=source.slice(start,source.indexOf('\n',start));
  assert.match(handler,/connectionEpoch\+\+;resetDeviceState\(\);/);
  assert.ok(handler.indexOf('resetDeviceState()')<handler.indexOf('setConnected()'));
 }
});

for(const stage of [0,1])test(`dashboard invalidates stale state when query ${stage} fails`,async()=>{
 const f=fixture(),pending=f.run();
 if(stage){f.reply(new Uint8Array());await turn();}
 f.fail(new Error('Device timed out'));await assert.rejects(pending,/Device timed out/);
 assert.equal(f.state.battery,null);assert.equal(f.state.wifi,'Unavailable');assert.equal(f.state.bluetooth,'Unavailable');
 assert.equal(f.calls.at(-1),'render');
});
for(const stage of [0,1])test(`old dashboard query ${stage} failure cannot invalidate a new session`,async()=>{
 const f=fixture(),pending=f.run();
 if(stage){f.reply(new Uint8Array());await turn();}
 f.ctx.connectionEpoch++;f.state.wifi='Connected';f.state.battery=99;
 f.fail(new Error('Old session ended'));await assert.rejects(pending,/Old session ended/);
 assert.equal(f.state.battery,99);assert.equal(f.state.wifi,'Connected');assert.ok(!f.calls.includes('render'));
});
