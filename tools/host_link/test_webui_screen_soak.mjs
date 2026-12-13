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
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
import assert from 'node:assert/strict';
import {screenSoak} from './webui_screen_soak.mjs';
function fixture(mode='complete'){
 const link=new EventTarget(),calls=[],reports=[];let clock=0,round=0,pending=false,closed=0;
 link.connected=true;link.close=async()=>{closed++;link.connected=false;};
 const send=(y,rows,width=240)=>{const payload=new Uint8Array(6+rows*width*2),view=new DataView(payload.buffer);view.setUint16(0,y,true);view.setUint16(2,rows,true);view.setUint16(4,width,true);const event=new Event('stream');event.detail={category:7,op:4,payload};link.dispatchEvent(event);};
 link.command=async(cat,op)=>{
  assert(!pending,'Commands must remain serial');assert(link.connected);pending=true;calls.push([cat,op]);await Promise.resolve();pending=false;
  if(cat===7&&op===1){round++;return new Uint8Array();}
  if(cat===7&&op===2){if(mode==='stop-fail')throw Error('Stop failed');return new Uint8Array();}
  assert.equal(cat,0);assert.equal(op,0x46);return Uint8Array.of(80,0,1,1,65,1,66);
 };
 const options={now:()=>clock,report:value=>reports.push(value),wait:async ms=>{
  clock+=ms;
  if(mode==='loss'){link.connected=false;link.dispatchEvent(new Event('disconnected'));return;}
  if(mode==='invalid'){send(0,1,100);return;}
  if(mode==='incomplete'){send(0,8);send(16,8);return;}
  if(mode==='stalled'&&clock>500)return;
  for(let y=0;y<320;y+=8)send(y,8);
 }};
 return {link,calls,reports,options,get closed(){return closed;},get rounds(){return round;}};
}
test('three rounds assemble real strips, serialize status, stop and close without exposing pixels',async()=>{
 const f=fixture();await screenSoak(f.link,f.options);assert.equal(f.rounds,3);assert.equal(f.closed,1);assert.equal(f.reports.length,3);
 for(const record of f.reports){assert(record.frames>0);assert.equal(record.width,240);assert.equal(record.height,320);assert.equal(record.elapsedMs,30000);assert.deepEqual(Object.keys(record),['suite','round','ok','width','height','frames','elapsedMs']);}
 assert.equal(f.calls.filter(([cat,op])=>cat===7&&op===2).length,3);
});
test('invalid strip geometry fails and stops instead of accepting only ACK',async()=>{
 const f=fixture('invalid');await assert.rejects(screenSoak(f.link,f.options),/geometry/);assert.deepEqual(f.calls.at(-1),[7,2]);assert.equal(f.rounds,1);assert.equal(f.closed,1);
});
test('lost session aborts with no stop or later command and no retry',async()=>{
 const f=fixture('loss');await assert.rejects(screenSoak(f.link,f.options),/lost/);assert.deepEqual(f.calls,[[7,1]]);assert.equal(f.closed,1);
});
test('missing strips never count as complete and deadline stops capture',async()=>{
 const f=fixture('incomplete');await assert.rejects(screenSoak(f.link,f.options),/30 seconds/);assert.equal(f.options.now(),30000);assert.deepEqual(f.calls.at(-1),[7,2]);assert.equal(f.reports.length,0);
});
test('failed stop closes session and cannot report success or start another round',async()=>{
 const f=fixture('stop-fail');await assert.rejects(screenSoak(f.link,f.options),/Stop failed/);assert.equal(f.rounds,1);assert.equal(f.closed,1);assert.equal(f.reports.length,0);
});
test('extended round rejects a stream that stalls after its first complete frame',async()=>{
 const f=fixture('stalled');
 await assert.rejects(screenSoak(f.link,{...f.options,rounds:1,roundMs:60000}),/30 seconds/);
 assert.equal(f.options.now(),30500);assert.equal(f.reports.length,0);
 assert.deepEqual(f.calls.at(-1),[7,2]);assert.equal(f.closed,1);
});
test('extended rounds require continuous complete frames and retain stop/reentry',async()=>{
 const f=fixture();await screenSoak(f.link,{...f.options,rounds:2,roundMs:60000});
 assert.equal(f.rounds,2);assert.equal(f.reports.length,2);
 for(const report of f.reports){assert.equal(report.elapsedMs,60000);assert.equal(report.frames,120);}
});
for(const options of [{rounds:0},{rounds:11},{roundMs:29999},{roundMs:600001}])test('invalid soak bounds close without starting: '+JSON.stringify(options),async()=>{
 const f=fixture();await assert.rejects(screenSoak(f.link,{...f.options,...options}),/Invalid screen/);
 assert.equal(f.calls.length,0);assert.equal(f.closed,1);
});

for(const fail of [false,true])test(`runner screen-soak dispatch preserves ${fail?'failure':'intentional close success'}`,async()=>{
 const source=readFileSync(new URL('./webui_acceptance.mjs',import.meta.url),'utf8');
 const begin=source.indexOf('try{\n await link.open(');assert(begin>=0);
 const reports=[],link={connected:false,open:async()=>{link.connected=true;},close:async()=>{link.connected=false;}};
 const context=vm.createContext({options:{suite:'screen-soak',username:'test'},base:{origin:'http://test'},link,
  process:{env:{HIGHBOY_WEB_PASSWORD:'not-logged'}},webLoginKey:async()=>new Uint8Array(),
  failures:0,passed:0,suiteClosedSession:false,realFetch:()=>{},console:{log:line=>reports.push(JSON.parse(line))},
  screenSoak:async()=>{await link.close();if(fail)throw Error('No complete frame');}});
 await vm.runInContext('(async()=>{'+source.slice(begin)+'})()',context);
 const summary=reports.at(-1);assert.equal(context.process.exitCode,fail?1:0);
 assert.equal(summary.passed,fail?0:1);assert.equal(summary.failures,fail?1:0);
 assert.equal(summary.connected,false);assert.equal(summary.suiteClosedSession,!fail);
 assert.equal(JSON.stringify(reports).includes('not-logged'),false);
});
