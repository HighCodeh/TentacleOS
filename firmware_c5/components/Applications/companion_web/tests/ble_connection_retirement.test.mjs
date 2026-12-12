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
import {GattSession} from '../src/gatt.mjs';
import {BleMonitorSession} from '../src/ble_monitor.mjs';
import {BleExposureSession} from '../src/ble_exposure.mjs';
import {BleDetectorSession} from '../src/ble_detector.mjs';
const models=[
 {name:'GATT',make:l=>new GattSession(l,new Uint8Array(7)),start:0x66,read:s=>s.status(),stop:s=>s.close(),readOp:0x76,stopOp:0x79},
 {name:'advertisements',make:l=>new BleMonitorSession(l),start:0x61,read:s=>s.read(),stop:s=>s.stop(),readOp:0xf0,stopOp:0xf2},
 {name:'exposure',make:l=>new BleExposureSession(l),start:0x61,read:s=>s.read(),stop:s=>s.stop(),readOp:0xf0,stopOp:0xf2},
 ...[0,1].map(kind=>({name:'detector '+kind,make:l=>new BleDetectorSession(l,kind),start:kind?0x64:0x65,read:s=>s.read(),stop:s=>s.stop(),readOp:0xf0,stopOp:0xf2}))
];
for(const model of models)for(const stage of ['start','read','stop'])for(const failure of [false,true]){
 test(`${model.name} disconnect during ${stage}, rejected=${failure}`,async()=>{
  const link=new EventTarget();link.connected=true;let listeners=0,finish;
  const add=link.addEventListener.bind(link),remove=link.removeEventListener.bind(link),registered=new Set();
  link.addEventListener=(name,fn)=>{registered.add(fn);listeners=registered.size;add(name,fn);};
  link.removeEventListener=(name,fn)=>{registered.delete(fn);listeners=registered.size;remove(name,fn);};
  const calls=[],selected=stage==='start'?model.start:stage==='read'?model.readOp:model.stopOp;
  link.command=async(_,op)=>{calls.push(op);if(op===selected)await new Promise((resolve,reject)=>{finish=()=>failure?reject(Error('old transport')):resolve();});return op===model.start?Uint8Array.of(1,0,0,0):new Uint8Array();};
  const session=model.make(link);let pending;
  if(stage==='start')pending=session.start();else{await session.start();pending=stage==='read'?model.read(session):model.stop(session);}
  const outcome=pending.then(()=>null,error=>error);await new Promise(resolve=>setImmediate(resolve));
  link.connected=false;link.dispatchEvent(new Event('disconnected'));link.connected=true;
  finish();const error=await outcome;
  if(stage==='stop')assert.equal(error,null);else assert.ok(error);
  const before=calls.length;await model.stop(session);await model.stop(session);
  assert.equal(calls.length,before);assert.equal(listeners,0);
 });
}
