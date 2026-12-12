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
const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const begin=source.indexOf("$('#wifi-sd-capture').onclick=");
const end=source.indexOf("$('#wifi-port-scanner').onclick=",begin);
function fixture(){
 const nodes=new Map(['#wifi-sd-capture','#radio-scan','#radio-scan-stop'].map(id=>[id,{}]));
 const calls=[];let complete;
 const context=vm.createContext({page:'wifi',connectionEpoch:1,survey:null,filePath:'/sdcard',fileOffset:50,filePages:[0,25],
  $:id=>nodes.get(id),runInteractive:work=>work(),link:{connected:true},
  disposeSurvey:()=>calls.push('dispose'),stopRadio:async()=>calls.push('stop'),
  showWifiSdCapture:()=>new Promise(resolve=>complete=resolve),
  render:()=>{calls.push('render:'+context.page);assert.equal(context.page,'folder');},
  loadFiles:async()=>calls.push('load:'+context.filePath)});
 vm.runInContext(source.slice(begin,end),context);
 return {nodes,calls,context,complete:value=>complete(value)};
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
test('completed Wi-Fi SD capture opens Files and resets pagination',async()=>{
 const f=fixture(),pending=f.nodes.get('#wifi-sd-capture').onclick();await turn();
 f.complete('/sdcard/wifi/pcap');await pending;
 assert.equal(f.context.page,'folder');assert.equal(f.context.filePath,'/sdcard/wifi/pcap');
 assert.equal(f.context.fileOffset,0);assert.equal(f.context.filePages.length,0);
 assert.deepEqual(f.calls,['dispose','stop','render:folder','load:/sdcard/wifi/pcap']);
});
for(const mode of ['closed','disconnected'])test('capture handoff stays put when '+mode,async()=>{
 const f=fixture(),pending=f.nodes.get('#wifi-sd-capture').onclick();await turn();
 if(mode==='disconnected')f.context.link.connected=false;
 f.complete(mode==='closed'?undefined:'/sdcard/wifi/pcap');await pending;
 assert.equal(f.context.page,'wifi');assert.deepEqual(f.calls,['dispose','stop']);
});
test('active survey finishes before opening capture',async()=>{
 const f=fixture();f.context.survey={stopAfterPass:()=>false};
 await assert.rejects(f.nodes.get('#wifi-sd-capture').onclick(),/Finishing/);
 assert.deepEqual(f.calls,[]);assert.equal(f.context.page,'wifi');
});
