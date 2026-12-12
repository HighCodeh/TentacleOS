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
import {createInteractiveAction} from '../src/interactive_action.mjs';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
import {parseWifiIdentity} from '../src/radios.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const gate=source.slice(source.indexOf('async function run(work, success) {'),source.indexOf('function panel('));
const handler=source.slice(source.indexOf('function showNetwork(data,values){'),source.indexOf('function renderUpdate(){'));
function fixture(command=async()=>new Uint8Array()){
 const notices=[],records=[],calls=[],events=new Map(),nodes=new Map();let reconnects=0;
 const node=selector=>{if(!nodes.has(selector))nodes.set(selector,{disabled:false,hidden:false,value:'secret',textContent:'',append(){}});return nodes.get(selector);};
 const callbacks=new Map();
 const dialog={isConnected:false,querySelector:node,addEventListener:(event,fn)=>callbacks.set(event,fn),showModal(){},remove(){this.isConnected=false;},close(){callbacks.get('close')();}};
 const link={connected:true,addEventListener:(name,fn)=>events.set(name,fn),removeEventListener:(name,fn)=>{if(events.get(name)===fn)events.delete(name);},command:async(...args)=>{calls.push(args.map(value=>value instanceof Uint8Array?value.slice():value));return command(...args);}};
 const context=vm.createContext({createInteractiveAction,refreshTask:null,navigationSequence:0,link:{connected:true},$:()=>({}),busy:false,connectionEpoch:0,link,parseWifiIdentity,Uint8Array,
  document:{createElement:tag=>tag==='dialog'?dialog:{append(){}},body:{append:()=>dialog.isConnected=true}},
  encode:value=>new TextEncoder().encode(value),notify:value=>notices.push(value),record:value=>records.push(value),$:()=>({onclick:()=>reconnects++})});
 vm.runInContext(gate+'\n'+handler,context);
 context.showNetwork(new Uint8Array(49),['Owned network','-40 dBm','6','WPA2','2.4 GHz']);
 return {context,dialog,node,link,events,calls,notices,records,reconnects:()=>reconnects,
  submit:()=>node('form').onsubmit({preventDefault(){}}),
  disconnect(){link.connected=false;context.connectionEpoch++;events.get('disconnected')?.();}};
}
test('busy connection reports contention without clearing credentials or disabling controls',async()=>{
 const f=fixture();f.context.busy=true;await f.submit();assert.equal(f.calls.length,0);assert.equal(f.node('input').value,'secret');assert.equal(f.node('button[type="submit"]').disabled,false);assert.match(f.notices[0],/finishing another request/);
 f.context.busy=false;await f.submit();assert.equal(f.calls.length,1);assert.equal(f.calls[0][2].length,96);assert.equal(f.node('input').value,'');assert.match(f.node('[data-status]').textContent,/does not confirm association/);
});
test('lost connection gives an uncertain result and reconnect action without replaying credentials',async()=>{
 let reject;const f=fixture(()=>new Promise((_,fail)=>reject=fail));const pending=f.submit();
 assert.equal(f.node('button[type="submit"]').disabled,true);assert.equal(f.node('[data-close]').disabled,false);
 await f.submit();assert.equal(f.calls.length,1);
 f.disconnect();assert.match(f.node('[data-status]').textContent,/result is not confirmed/);assert.equal(f.node('[data-reconnect]').hidden,false);
 reject(Error('signal timed out'));await pending;assert.match(f.node('[data-status]').textContent,/check the uplink before retrying/);
 f.node('[data-reconnect]').onclick();assert.equal(f.reconnects(),1);assert.equal(f.calls.length,1);assert.equal(f.events.size,0);
});
test('connected device rejection stays visible and permits a manual retry',async()=>{
 const f=fixture(async()=>{throw Error('Operation failed (status 5).');});await f.submit();assert.equal(f.node('[data-status]').textContent,'Operation failed (status 5).');assert.equal(f.node('button[type="submit"]').disabled,false);assert.equal(f.node('[data-reconnect]').hidden,true);
});
test('closing during connection does not revive the dialog or report stale success',async()=>{
 let resolve;const f=fixture(()=>new Promise(done=>resolve=done));const pending=f.submit();f.dialog.close();resolve(new Uint8Array());await pending;assert.equal(f.dialog.isConnected,false);assert.equal(f.events.size,0);assert.equal(f.records.length,0);
});
test('uplink check reads identity without resubmitting Wi-Fi credentials',async()=>{
 const response=new Uint8Array(19);response.set([192,168,0,155],7);response.set([192,168,0,1],15);
 const f=fixture(async()=>response);await f.node('[data-check]').onclick();assert.deepEqual(f.calls[0].slice(0,2),[1,0x4f]);assert.match(f.node('[data-status]').textContent,/192.168.0.155/);assert.match(f.node('[data-status]').textContent,/not the selected network identity/);
 response.fill(0);await f.node('[data-check]').onclick();assert.match(f.node('[data-status]').textContent,/No uplink IPv4 address yet/);
});
test('saved password uses only the SSID and clears temporary credential bytes',async()=>{
 let retained;const f=fixture(async(cat,op,payload)=>{retained=payload;return new Uint8Array();});await f.node('[data-saved]').onclick();assert.equal(f.calls[0][2].length,32);assert.ok(retained.every(value=>value===0));assert.equal(f.node('input').value,'');
});
