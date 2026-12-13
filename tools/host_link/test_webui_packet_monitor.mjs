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
import {packetMonitorSuite} from './webui_packet_monitor.mjs';
function fixture(){
 const link=new EventTarget(),calls=[],reports=[];let closed=0;const snapshot=new Uint8Array(254);snapshot[51]=6;
 link.connected=true;link.close=async()=>{closed++;link.connected=false;};
 link.command=async(cat,op,data)=>{
  calls.push([cat,op]);
  if(cat===1&&op===0x25){assert.deepEqual([...data],[4,0,1,0,1]);return Uint8Array.of(7,0,0,0);}
  if(cat===255&&op===0xf0)return Uint8Array.of(1);
  if(cat===255&&op===0xf2){assert.deepEqual([...data],[7,0,0,0]);return new Uint8Array();}
  if(cat===0&&op===5)return snapshot;
  if(cat===0&&op===0x46)return Uint8Array.of(80,0,1,1,65,1,66);
  throw Error('Unexpected command');
 };
 return {link,calls,reports,snapshot,options:{wait:async()=>{},report:value=>reports.push(value)},get closed(){return closed;}};
}
test('two record-off rounds accept zero activity, stop before status and disclose only counters',async()=>{
 const f=fixture();await packetMonitorSuite(f.link,f.options);
 assert.equal(f.reports.length,2);assert(f.reports.every(x=>x.packets===0&&x.channel===6&&x.record===false));
 assert.equal(f.calls.filter(([cat,op])=>cat===0&&op===5).length,8);
 assert.equal(f.calls.filter(([cat,op])=>cat===255&&op===0xf2).length,2);
 for(let i=0;i<f.calls.length;i++)if(f.calls[i][1]===0x46)assert.deepEqual(f.calls[i-1],[255,0xf2]);
 assert.equal(f.closed,0);assert(f.link.connected);
});
test('invalid channel fails, still stops, and never begins a second round',async()=>{
 const f=fixture();f.snapshot[51]=255;await assert.rejects(packetMonitorSuite(f.link,f.options),/channel/);
 assert.equal(f.calls.filter(([cat,op])=>cat===1&&op===0x25).length,1);assert.deepEqual(f.calls.at(-1),[255,0xf2]);assert.equal(f.reports.length,0);
});
test('session loss issues no subsequent stop or device commands on retired connection',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op,data)=>{if(op===5){f.link.connected=false;f.link.dispatchEvent(new Event('disconnected'));throw Error('Connection ended');}return command(cat,op,data);};
 await assert.rejects(packetMonitorSuite(f.link,f.options),/ended/);assert(!f.calls.some(([,op])=>op===0xf2||op===0x46));assert.equal(f.reports.length,0);
});
test('failed stop closes transport and fails without falsely reporting a completed round',async()=>{
 const f=fixture(),command=f.link.command;f.link.command=async(cat,op,data)=>{if(op===0xf2)throw Error('Stop busy');return command(cat,op,data);};
 await assert.rejects(packetMonitorSuite(f.link,f.options),/Stop busy/);assert.equal(f.closed,1);assert.equal(f.reports.length,0);
});
