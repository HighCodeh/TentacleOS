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
import {surveySoak} from './webui_survey_soak.mjs';
function fixture(){
 const link=new EventTarget(),calls=[],reports=[];let clock=0,closed=0;
 link.connected=true;link.close=async()=>{closed++;link.connected=false;};
 link.command=async(cat,op,data)=>{
  calls.push([cat,op]);
  if(cat===1&&op===0x50)return Uint8Array.of(0);
  if(cat===0&&op===5)return data[0]===255?Uint8Array.of(1,0):new Uint8Array(49).fill(65);
  if(cat===0&&op===0x46)return Uint8Array.of(80,0,1,1,65,1,66);
  return new Uint8Array();
 };
 return {link,calls,reports,options:{now:()=>clock,wait:async ms=>{clock+=ms;},report:value=>reports.push(value)},get closed(){return closed;}};
}
test('three finite real-client survey passes report only counts and check device state; close once',async()=>{
 const f=fixture();await surveySoak(f.link,f.options);
 assert.equal(f.calls.filter(([cat,op])=>cat===1&&op===0x2a).length,3);
 assert.equal(f.calls.filter(([cat,op])=>cat===0&&op===0x46).length,3);
 assert.equal(f.reports.length,3);assert.deepEqual(f.reports.map(x=>x.count),[1,1,1]);
 assert(f.reports.every(x=>x.ok&&x.phase==='complete'&&!('records'in x)));assert.equal(f.closed,1);
});
test('session loss reports phase/reason and stops without retrying or starting a second pass',async()=>{
 const f=fixture(),command=f.link.command;
 f.link.command=async(cat,op,data)=>{if(op===0x50){f.link.connected=false;f.link.dispatchEvent(new CustomEvent('disconnected',{detail:'Companion session expired. Reconnect.'}));throw Error('HTTP 401');}return command(cat,op,data);};
 await assert.rejects(surveySoak(f.link,f.options),/HTTP 401/);
 assert.equal(f.reports.length,1);assert.equal(f.reports[0].phase,'wait');assert.match(f.reports[0].disconnectReason,/expired/);assert.equal(f.reports[0].ok,false);assert.equal(f.closed,1);
 assert.equal(f.calls.filter(([cat,op])=>cat===1&&op===0x2a).length,1);
});
test('a stalled pass has bounded deadline and closes rather than masking failure',async()=>{
 const f=fixture();let time=0;f.options.now=()=>time;f.options.wait=async()=>{time+=61000;};
 await assert.rejects(surveySoak(f.link,f.options),/60 seconds/);assert.equal(f.closed,1);assert.equal(f.reports[0].elapsedMs,61000);assert.equal(f.reports[0].phase,'wait');
});

for(const fail of [false,true])test('actual runner dispatch '+(fail?'propagates failure':'accepts intentional closed session'),async()=>{
 const source=readFileSync(new URL('./webui_acceptance.mjs',import.meta.url),'utf8');
 const begin=source.indexOf('try{\n await link.open(');assert(begin>=0);
 const reports=[],link={connected:false,open:async()=>{link.connected=true;},close:async()=>{link.connected=false;}};
 const context=vm.createContext({options:{suite:'survey-soak',username:'test'},base:{origin:'http://test'},link,
  process:{env:{HIGHBOY_WEB_PASSWORD:'not-logged'}},webLoginKey:async()=>new Uint8Array(),
  failures:0,passed:0,suiteClosedSession:false,realFetch:()=>{},console:{log:line=>reports.push(JSON.parse(line))},
  surveySoak:async()=>{await link.close();if(fail)throw Error('Survey timed out');}});
 await vm.runInContext('(async()=>{'+source.slice(begin)+'})()',context);
 const summary=reports.at(-1);assert.equal(context.process.exitCode,fail?1:0);
 assert.equal(summary.passed,fail?0:1);assert.equal(summary.failures,fail?1:0);
 assert.equal(summary.connected,false);assert.equal(summary.suiteClosedSession,!fail);
 assert.equal(JSON.stringify(reports).includes('not-logged'),false);
});
