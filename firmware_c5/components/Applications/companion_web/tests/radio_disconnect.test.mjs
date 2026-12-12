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
import {RadioSurvey} from '../src/radio_survey.mjs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
function fixture(page='wifi'){
 const nodes=new Map(['#radio-scan','#radio-scan-stop','#scan-status','#radio-results'].map(id=>[id,{disabled:false,textContent:'stale results',className:'table'}]));
 const timers=[],cancelled=[],events=new Map();
 const context=vm.createContext({page,RadioSurvey,link:{connected:true,command:async()=>new Uint8Array(),addEventListener:(name,fn)=>events.set(name,fn)},
  $:id=>nodes.get(id),clearTimeout:id=>cancelled.push(id),setTimeout:(fn,delay)=>{timers.push({fn,delay});return timers.length;},notify:()=>{},busy:false,
  run:work=>work(),document:{querySelector:()=>null}});
 const section=(from,to)=>source.slice(source.indexOf(from),source.indexOf(to,source.indexOf(from)));
 vm.runInContext(section('let survey=null,surveyTimer=null;','function renderRadioScan()')+
  section('function startSurvey(wifi){','function resetSurveyTable(wifi){')+
  section('async function pollSurvey(job){','async function readBluetoothIdentity(){')+
  section('function disconnectSurvey(){','function showNetwork('),context);
 return {context,nodes,timers,cancelled,events,get job(){return vm.runInContext('survey',context);}};
}
for(const page of ['wifi','bluetooth'])test(page+' disconnection retires survey, controls and stale rows; reconnect starts fresh',()=>{
 const f=fixture(page);f.context.startSurvey(page==='wifi');const old=f.job;
 assert.equal(f.nodes.get('#radio-scan').disabled,true);assert.equal(f.nodes.get('#radio-scan-stop').disabled,false);
 f.context.link.connected=false;f.events.get('disconnected')();
 assert.equal(old.cancelled,true);assert.equal(f.job,null);assert.ok(f.cancelled.includes(1));
 assert.equal(f.nodes.get('#radio-scan').disabled,true);assert.equal(f.nodes.get('#radio-scan-stop').disabled,true);
 assert.match(f.nodes.get('#scan-status').textContent,/Reconnect/);assert.match(f.nodes.get('#radio-results').textContent,/cleared/);
 f.context.link.connected=true;f.context.startSurvey(page==='wifi');assert.ok(f.job);assert.notEqual(f.job,old);assert.equal(f.job.phase,'start');
 assert.equal(f.nodes.get('#radio-scan-stop').disabled,false);
});
test('disconnect during pending status response cannot revive controls or rearm timer',async()=>{
 const f=fixture();let resolve;
 f.context.link.command=()=>new Promise(done=>resolve=done);
 f.context.startSurvey(true);const old=f.job;old.phase='wait';old.deadline=Date.now()+45000;
 const pending=f.context.pollSurvey(old);
 f.context.link.connected=false;f.events.get('disconnected')();resolve(Uint8Array.of(0));await pending;
 assert.equal(f.job,null);assert.equal(f.timers.length,1);assert.equal(f.nodes.get('#radio-scan-stop').disabled,true);
 assert.match(f.nodes.get('#scan-status').textContent,/Disconnected/);
});
test('disconnection away from radio page retires work without touching unrelated DOM',()=>{
 const f=fixture('settings');f.nodes.clear();assert.doesNotThrow(()=>f.events.get('disconnected')());assert.equal(f.job,null);
});

test('connected survey replaces empty invitation immediately but retains previous results',()=>{
 const f=fixture(),results=f.nodes.get('#radio-results');results.className='empty';results.textContent='Connect to begin the survey.';
 f.context.startSurvey(true);assert.equal(results.textContent,'Waiting for the first results…');assert.equal(f.nodes.get('#scan-status').textContent,'Starting survey…');
 f.context.disposeSurvey();results.className='table-wrap';results.textContent='Previous networks';
 f.context.startSurvey(true);assert.equal(results.textContent,'Previous networks');
});
test('stop intent survives polling and previous rows remain until a new record arrives',async()=>{
 const f=fixture();f.context.startSurvey(true);const job=f.job;job.phase='wait';
 vm.runInContext(source.slice(source.indexOf("  $('#radio-scan-stop').onclick="),source.indexOf("\n",source.indexOf("  $('#radio-scan-stop').onclick="))),f.context);
 f.nodes.get('#radio-scan-stop').onclick();assert.equal(job.continuous,false);
 let event={phase:'scanning'},resets=0,records=0;
 job.step=async()=>event;f.context.resetSurveyTable=()=>resets++;f.context.appendSurveyRecord=()=>records++;f.context.record=()=>{};
 await f.context.pollSurvey(job);assert.equal(f.nodes.get('#scan-status').textContent,'Finishing this pass…');
 event={phase:'reading',count:2};await f.context.pollSurvey(job);assert.equal(resets,0);assert.match(f.nodes.get('#scan-status').textContent,/Finishing this pass/);
 event={phase:'record',index:0,count:2};await f.context.pollSurvey(job);assert.equal(resets,1);assert.equal(records,1);assert.match(f.nodes.get('#scan-status').textContent,/Finishing this pass/);
 event={phase:'record',index:1,count:2};await f.context.pollSurvey(job);assert.equal(resets,1);
 event={phase:'complete',count:2,repeat:false};await f.context.pollSurvey(job);assert.equal(f.job,null);assert.equal(f.nodes.get('#radio-scan').disabled,false);assert.equal(f.nodes.get('#radio-scan-stop').disabled,true);assert.equal(f.nodes.get('#scan-status').textContent,'2 networks');
});
