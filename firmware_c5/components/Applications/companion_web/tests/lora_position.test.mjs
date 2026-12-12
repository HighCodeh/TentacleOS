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
import {bindLoRaPosition} from '../src/lora_position.mjs';
import {encodeLoRaPosition} from '../src/lora.mjs';

const saved={enabled:true,latitude:-23,longitude:44,altitude:123};
function fixture(command,options={}){
 const controls=Object.fromEntries(['read','enabled','lat','lon','alt','save','status','form'].map(name=>[name,{isConnected:true,disabled:false,value:'',checked:false,textContent:''}]));
 const editor=bindLoRaPosition({command},{querySelector:selector=>controls[selector.slice('#mt-position-'.length)]},async work=>work(),options);
 return {controls,editor};
}
test('position editor requires an owned session and complete read before a checked save',async()=>{
 const calls=[];
 const {controls:c,editor}=fixture(async(cat,op,data)=>{calls.push([cat,op,data]);return data||encodeLoRaPosition(saved);});
 assert.ok(c.read.disabled);await c.read.onclick();assert.equal(calls.length,0);
 editor.setActive(true);assert.ok(!c.read.disabled&&c.save.disabled);
 await c.read.onclick();assert.equal(c.lat.value,-23);assert.ok(!c.save.disabled);
 c.alt.value='';await assert.rejects(c.form.onsubmit({preventDefault(){}}),/all coordinates/);assert.equal(calls.length,1);
 c.alt.value='456';await c.form.onsubmit({preventDefault(){}});assert.equal(calls[1][1],0x29);assert.equal(c.alt.value,456);assert.equal(c.status.textContent,'Position saved.');
 editor.setActive(false);assert.ok(c.save.disabled&&c.read.disabled);editor.setActive(true);assert.ok(c.save.disabled&&!c.read.disabled);
 editor.dispose();assert.equal(c.form.onsubmit,null);
});
test('ending a mesh session while reading discards its result even after a new session starts',async()=>{
 let release,calls=0;
 const {controls:c,editor}=fixture(()=>{calls++;return new Promise(resolve=>{release=resolve;});});
 editor.setActive(true);const reading=c.read.onclick();assert.ok(c.read.disabled);
 editor.setActive(false);editor.setActive(true);await c.read.onclick();assert.equal(calls,1);
 release(encodeLoRaPosition(saved));await reading;assert.ok(c.save.disabled&&!c.read.disabled);assert.equal(c.lat.value,'');
 const next=c.read.onclick();release(encodeLoRaPosition(saved));await next;assert.ok(!c.save.disabled);
});
test('position read errors revoke writes and disposal prevents late DOM changes',async()=>{
 let fail=false,release;
 const {controls:c,editor}=fixture(async()=>{if(fail)throw new Error('storage failed');if(release===null)return new Promise(resolve=>{release=resolve;});return encodeLoRaPosition(saved);});
 editor.setActive(true);await c.read.onclick();fail=true;await assert.rejects(c.read.onclick(),/storage failed/);assert.ok(c.save.disabled);assert.equal(c.status.textContent,'storage failed');
 fail=false;release=null;const pending=c.read.onclick();editor.dispose();const message=c.status.textContent;release(encodeLoRaPosition({...saved,latitude:12}));await pending;assert.equal(c.status.textContent,message);assert.equal(c.lat.value,-23);
});

test('MeshCore position uses its own commands and never sends an altitude',async()=>{
 const calls=[];const {controls:c,editor}=fixture(async(cat,op,data)=>{calls.push([cat,op,data]);return data||encodeLoRaPosition({...saved,altitude:0});},{meshcore:true});
 editor.setActive(true);await c.read.onclick();assert.equal(calls[0][1],0x2A);
 c.alt.value='999';await c.form.onsubmit({preventDefault(){}});assert.equal(calls[1][1],0x2B);assert.equal(c.alt.value,0);
 editor.setActive(false);assert.match(c.status.textContent,/Join MeshCore/);
});
