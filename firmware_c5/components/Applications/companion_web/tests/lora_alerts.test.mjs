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
import {bindLoRaAlerts} from '../src/lora_alerts.mjs';
function fixture(command){
 const link=new EventTarget();link.connected=true;link.command=command;
 const controls=Object.fromEntries(['read','toggle','status'].map(key=>[key,{isConnected:true,checked:false,textContent:''}]));
 const editor=bindLoRaAlerts(link,{querySelector:s=>controls[s.slice('[data-alerts-'.length,-1)]},work=>work());
 return {link,controls,editor};
}
test('alerts require a valid read before saving the shared preference',async()=>{
 const calls=[];const {controls:c}=fixture(async(cat,op,data)=>{calls.push([cat,op,data]);return data||Uint8Array.of(1);});
 assert.ok(c.toggle.disabled);await c.read.onclick();assert.ok(c.toggle.checked&&!c.toggle.disabled);
 c.toggle.checked=false;await c.toggle.onchange();assert.equal(calls[1][0],13);assert.equal(calls[1][1],0x2D);assert.deepEqual([...calls[1][2]],[0]);
});
test('disconnect/reconnect discards old replies and requires a fresh read',async()=>{
 let resolve;const {link,controls:c,editor}=fixture(()=>new Promise(r=>resolve=r));
 const pending=c.read.onclick();link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;link.dispatchEvent(new Event('connected'));
 resolve(Uint8Array.of(1));await pending;assert.ok(c.toggle.disabled);assert.equal(c.toggle.checked,false);
 const again=c.read.onclick();editor.dispose();resolve(Uint8Array.of(1));await again;assert.equal(c.toggle.checked,false);assert.equal(c.read.onclick,null);
});
test('malformed replies revoke writes',async()=>{
 const {controls:c}=fixture(async()=>Uint8Array.of(2));await assert.rejects(c.read.onclick(),/Invalid/);assert.ok(c.toggle.disabled);
});
