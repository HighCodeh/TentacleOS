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
import {TerminalLog} from '../src/terminal_log.mjs';
import {createInteractiveAction} from '../src/interactive_action.mjs';
import {readFileSync} from 'node:fs';
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
for(const change of ['none','replacement','navigation','disconnect','reconnect','edited','failure'])test('terminal preserves draft after '+change,async()=>{
 const original={value:' battery '},nodes=new Map([['#content',{}],['#console-output',{}],['#console-form',{}],['#console-command',original],...['#console-pause','#console-latest','#console-clear','#console-status','#console-run'].map(id=>[id,{}])]);
 let resolve,reject,pending,request;
 const ctx=vm.createContext({connectionEpoch:1,terminalPaused:false,refreshTerminal:()=>{},logLines:[],panel:()=>'',encode:s=>s,$:id=>nodes.get(id),runInteractive:fn=>(pending=fn()),
  link:{connected:true,command:(...args)=>{request=args;return new Promise((yes,no)=>{resolve=yes;reject=no;});}}});
 vm.runInContext(source.slice(source.indexOf('function renderTerminal(){'),source.indexOf('const settingsQueue=')),ctx);
 ctx.renderTerminal();let prevented=false;nodes.get('#console-form').onsubmit({preventDefault(){prevented=true;}});
 assert.equal(prevented,true);assert.deepEqual(request,[0,0x47,'battery']);
 if(change==='replacement')nodes.set('#console-command',{value:'status'});
 if(change==='navigation')nodes.delete('#console-command');
 if(change==='disconnect')ctx.link.connected=false;
 if(change==='reconnect')ctx.connectionEpoch++;
 if(change==='edited')original.value='status';
 if(change==='failure'){reject(Error('console unavailable'));await assert.rejects(pending,/console unavailable/);}
 else{resolve(new Uint8Array());await pending;}
 assert.equal(original.value,change==='none'?'':change==='edited'?'status':' battery ');
 if(change==='replacement')assert.equal(nodes.get('#console-command').value,'status');
});

for(const change of ['none','foreground','navigation','disconnect','reconnect','panel'])test('terminal admission during telemetry: '+change,async()=>{
 const nodes=new Map(),events=[],commands=[];
 const $=id=>{if(!nodes.has(id))nodes.set(id,{value:'battery',firstElementChild:{}});return nodes.get(id);};
 const ctx=vm.createContext({$,createInteractiveAction,busy:false,refreshTask:null,navigationSequence:0,connectionEpoch:1,
  terminalPaused:false,refreshTerminal(){},logLines:[],panel:()=>'',encode:s=>s,record(){},notify:message=>events.push(message),
  link:{connected:true,command:async(...args)=>commands.push(args)}});
 vm.runInContext(source.slice(source.indexOf('async function run(work, success) {'),source.indexOf('function panel('))+'\n'+
  source.slice(source.indexOf('function renderTerminal(){'),source.indexOf('const settingsQueue=')),ctx);
 ctx.renderTerminal();let release;
 const background=ctx.run(()=>new Promise(resolve=>release=resolve));
 if(change!=='foreground')ctx.refreshTask=background;
 const submitted=$('#console-form').onsubmit({preventDefault(){}});
 await new Promise(setImmediate);assert.deepEqual(commands,[]);
 if(change==='navigation')ctx.navigationSequence++;
 if(change==='disconnect')ctx.link.connected=false;
 if(change==='reconnect')ctx.connectionEpoch++;
 if(change==='panel')$('#content').firstElementChild={};
 release();await submitted;await background;
 assert.deepEqual(commands,change==='none'?[[0,0x47,'battery']]:[]);
 assert.equal($('#console-command').value,change==='none'?'':'battery');
 assert.equal(events.length,change==='foreground'?1:0);
 if(change==='foreground')assert.match(events[0],/finishing another request/);
 assert.equal(ctx.busy,false);
});

for(const paused of [false,true])test('terminal log rendering respects pause='+paused,()=>{
 const output={textContent:'old',scrollHeight:1000,scrollTop:200,clientHeight:200};
 const ctx=vm.createContext({terminalPaused:paused,logLines:['new'], $:()=>output});
 vm.runInContext(source.slice(source.indexOf('function refreshTerminal(){'),source.indexOf("link.addEventListener('log',event=>",source.indexOf('function refreshTerminal(){'))),ctx);
 ctx.refreshTerminal();assert.equal(output.textContent,paused?'old':'new');assert.equal(output.scrollTop,200);
 output.scrollTop=800;ctx.refreshTerminal();assert.equal(output.scrollTop,paused?800:1000);
});

test('terminal pause retains assembled output, clear resets it, and follow resumes',()=>{
 const output={textContent:'',scrollHeight:1000,scrollTop:100,clientHeight:200};
 const nodes=new Map([['#content',{}],['#console-output',output],...['#console-form','#console-command','#console-pause','#console-latest','#console-clear','#console-status','#console-run'].map(id=>[id,{}])]);
 const lines=[],buffer=new TerminalLog(lines),ctx=vm.createContext({terminalPaused:false,terminalLog:buffer,logLines:lines,panel:()=>'', $:id=>nodes.get(id)});
 vm.runInContext(source.slice(source.indexOf('function refreshTerminal(){'),source.indexOf("link.addEventListener('log',event=>",source.indexOf('function refreshTerminal(){'))),ctx);
 vm.runInContext(source.slice(source.indexOf('function renderTerminal(){'),source.indexOf('const settingsQueue=')),ctx);
 const append=text=>buffer.append(Uint8Array.of(0,0,...new TextEncoder().encode(text)));
 ctx.renderTerminal();nodes.get('#console-pause').onclick();append('part');append('ial\n');ctx.refreshTerminal();assert.equal(output.textContent,'');
 nodes.get('#console-latest').onclick();assert.equal(output.textContent,'[P4] partial');assert.equal(output.scrollTop,1000);
 append('unfinished');nodes.get('#console-clear').onclick();assert.equal(output.textContent,'');assert.equal(lines.length,0);
 append('new');ctx.refreshTerminal();assert.equal(output.textContent,'[P4] new');
});
