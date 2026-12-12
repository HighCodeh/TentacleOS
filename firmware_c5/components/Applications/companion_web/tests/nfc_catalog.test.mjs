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
import {NfcCatalogSession,parseCatalog} from '../src/nfc_catalog.mjs';
import {NfcProtocolSession} from '../src/nfc_protocol.mjs';
const record=()=>{const bytes=new Uint8Array(50);bytes[33]=6;bytes[34]=4;bytes[35]=0x42;return bytes;};
const ticket=()=>Uint8Array.of(1,0,0,0);
const response=(name='card.nfc')=>{const text=new TextEncoder().encode(name),bytes=new Uint8Array(19+text.length);bytes[0]=1;bytes[2]=1;bytes[10]=16;bytes[14]=1;bytes[15]=1;bytes[18]=text.length;bytes.set(text,19);return bytes;};
test('catalog parses sliced responses and preserves filename byte limits',()=>{
 const bytes=response(),backing=new Uint8Array(bytes.length+7);backing.set(bytes,3);
 assert.deepEqual(parseCatalog(backing.subarray(3,3+bytes.length),1),{running:false,error:0,cursor:16,more:true,rejected:0,files:[{name:'card.nfc',loadable:true}]});
 assert.equal(parseCatalog(response('a'.repeat(127)),1).files[0].loadable,false);
});
for(const [name,change] of Object.entries({version:b=>b[0]=2,ticket:b=>b[2]=2,running:b=>b[1]=2,count:b=>b[14]=5,more:b=>b[15]=2,pendingEntries:b=>b[1]=1,zeroName:b=>b[18]=0,longName:b=>b[18]=128}))test('catalog rejects '+name,()=>{const bytes=response();change(bytes);assert.throws(()=>parseCatalog(bytes,1));});
test('catalog rejects unsafe paths and trailing data',()=>{
 for(const name of ['../x.nfc','a/b.nfc','a\\b.nfc','a\0.nfc','a\n.nfc'])assert.throws(()=>parseCatalog(response(name),1));
 const bytes=response();assert.throws(()=>parseCatalog(bytes.subarray(0,-1),1));const extra=new Uint8Array(bytes.length+1);extra.set(bytes);assert.throws(()=>parseCatalog(extra,1));
});
test('catalog encodes identity and cursor, drains busy cleanup with explicit acknowledgement',async()=>{
 const calls=[];let stops=0;
 const link={connected:true,command:async(category,op,payload)=>{assert.equal(category,0x12);calls.push([op,payload.slice()]);if(op===0x58)return ticket();if(op===0x59)return response();return Uint8Array.of(++stops<3?1:0);}};
 const session=new NfcCatalogSession(link,record());await session.batch(16);assert.deepEqual(Array.from(calls[0][1]),[6,4,0x42,0,0,0,0,0,0,0,0,0,16,0,0,0]);
 assert.equal((await session.status()).files[0].name,'card.nfc');await session.close({wait:async()=>{}});assert.equal(stops,3);assert.equal(session.attempted,false);
});
test('catalog close waits for start and uses its returned ticket',async()=>{
 let resolve;const calls=[];const link={connected:true,command:async(c,op,p)=>{calls.push(op);if(op===0x58)return new Promise(r=>resolve=r);assert.deepEqual(p,ticket());return Uint8Array.of(0);}};
 const session=new NfcCatalogSession(link,record());const start=session.batch(0);await Promise.resolve();const close=session.close();resolve(ticket());await start;await close;assert.deepEqual(calls,[0x58,0x5a]);
});
test('catalog lost acknowledgement disconnects, malformed cleanup stays retryable',async()=>{
 let disconnected=0;const link={connected:true,close:async()=>disconnected++,command:async()=>new Uint8Array(0)};
 const session=new NfcCatalogSession(link,record());await assert.rejects(session.batch(0));await session.close();assert.equal(disconnected,1);
 let valid=false;link.command=async(c,op)=>op===0x58?ticket():valid?Uint8Array.of(0):new Uint8Array(0);
 const retry=new NfcCatalogSession(link,record());await retry.batch(0);await assert.rejects(retry.close());assert.equal(retry.attempted,true);valid=true;await retry.close();assert.equal(retry.attempted,false);
});
test('matching load sends identity before filename and does not emulate',async()=>{
 const calls=[];const session=new NfcProtocolSession({connected:true,command:async(c,op,p)=>{calls.push([c,op,p.slice()]);return ticket();}});
 await session.load(6,'tag.nfc',record());assert.equal(calls.length,1);assert.deepEqual(calls[0].slice(0,2),[0x12,0x20]);assert.deepEqual(Array.from(calls[0][2].subarray(0,14)),[45,25,6,4,0x42,0,0,0,0,0,0,0,0,0]);assert.equal(new TextDecoder().decode(calls[0][2].subarray(14)),'tag.nfc');assert.equal(session.operation,25);
});
test('matching load rejects wrong protocol and overlong filename before command',async()=>{
 const session=new NfcProtocolSession({command:async()=>assert.fail('must not send')});await assert.rejects(session.load(7,'tag.nfc',record()));await assert.rejects(session.load(6,'a'.repeat(110),record()));assert.equal(session.used,false);
});
