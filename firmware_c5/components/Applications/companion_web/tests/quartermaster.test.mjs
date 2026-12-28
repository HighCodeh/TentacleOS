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
import {createQuartermasterClient,parseQuartermaster,showQuartermaster} from '../src/quartermaster.mjs';
const encode=value=>new TextEncoder().encode(JSON.stringify(value));
const state={version:1,active:0,running:0,finishing:0,paused:0,quiet:0,gps:0,gps_online:0,storage:1,wifi:1,ble:0,saturated:0,owner:1,wifi_unique:0,ble_unique:0,rows:0,observations:0,unlocated:0,alerts:0,storage_errors:0,dropped:0,invalid:0,elapsed_s:0,baud:9600,recent_count:0,alert_pages:0,quiet_s:0,gps_errors:0,alert_suppressed:0,message:'Ready'};
test('Quartermaster validates states, bounds, GPS and received strings',()=>{
 assert.deepEqual(parseQuartermaster(encode(state)),state);
 assert.throws(()=>parseQuartermaster(encode({...state,version:2})));
 assert.throws(()=>parseQuartermaster(encode({...state,alert_pages:9})));
 assert.throws(()=>parseQuartermaster(encode({...state,gps:1,latitude:95,longitude:0})));
 assert.throws(()=>parseQuartermaster(new Uint8Array([255])));
 const alert={name:'<img src=x> "quoted"',address:'02:00:00:00:00:01',source:2,rssi:-55,id:3,category:'Watchlist',reason:'Received name',confidence:2,located:0};
 assert.deepEqual(parseQuartermaster(encode(alert),1),alert);
});
test('Quartermaster routes controls and paging through the common transport',async()=>{
 const calls=[];const link={command:async(category,op,payload)=>{calls.push([category,op,...payload]);return encode(state);}};
 const client=createQuartermasterClient(link);
 for(const action of ['start','stop','pause','quiet','baud'])await client.control(action);
 await client.status();
 assert.deepEqual(calls,[[0,0x8b,0],[0,0x8b,1],[0,0x8b,2],[0,0x8b,3],[0,0x8b,4],[0,0x8c,0]]);
 await assert.rejects(client.control('invalid'));
 await assert.rejects(client.status(43));
});

class Element extends EventTarget {
 constructor(){super();this.nodes=new Map();this.style={setProperty(key,value){this[key]=value;},removeProperty(key){delete this[key];}};this.dataset={};this.children=[];this.classList={toggle(){}};this.textContent='';}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 close(){this.closed=true;this.dispatchEvent(new Event('close'));}
 showModal(){} remove(){} replaceChildren(){this.children=[];} append(item){this.children.push(item);} setAttribute(name,value){this[name]=value;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
async function modal({owner=1,active=1,disconnect=false,saveFailure=false}={}){
 const previous=globalThis.document,dialog=new Element(),commands=[],waiters=[];
 globalThis.document={createElement:()=>dialog,body:{append(){}}};
 let current={...state,active,running:active,owner};
 const link=new EventTarget();link.command=async(_category,op,payload)=>{
  commands.push([op,payload[0]]);
  if(op===0x8b&&payload[0]===1)current={...current,active:0,running:0,storage_errors:saveFailure?1:0};
  if(op===0x8c&&payload[0]===17)return encode({version:1,present:0,available:1,sites:0,upload_supported:false});
  return encode(current);
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});
  await turn();
  if(disconnect)link.dispatchEvent(new Event('disconnected'));
  else dialog.querySelector('[data-close]').onclick();
  for(const resolve of waiters.splice(0))resolve();
  if(saveFailure){await turn();assert.ok(!dialog.closed);assert.match(dialog.querySelector('[data-status]').textContent,/Save incomplete/);dialog.querySelector('[data-close]').onclick();}
  await done;
  return commands;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
}
test('closing the Companion owner saves before dismissing',async()=>{
 const commands=await modal();assert.ok(commands.some(([op,action])=>op===0x8b&&action===1));
});
test('closing a native-owned drive only closes its read-only view',async()=>{
 const commands=await modal({owner:0});assert.ok(commands.every(([op])=>op!==0x8b));
});
test('disconnect dismisses the view without sending commands on a lost link',async()=>{
 const commands=await modal({disconnect:true});assert.ok(commands.every(([op])=>op!==0x8b));
});
test('a failed save remains visible until explicitly dismissed',async()=>{
 await modal({saveFailure:true});
});

test('keys are validated, sent through the shared route and never returned',async()=>{
 const status={version:1,present:3,available:1,sites:1,upload_supported:false};
 let last,payloadRef;
 const client=createQuartermasterClient({command:async(category,operation,payload)=>{
  last=[category,operation,...payload];payloadRef=payload;return encode(status);
 }});
 assert.deepEqual(await client.setKey(1,'fixture-token'),status);
 assert.deepEqual(last.slice(0,4),[0,0x8b,5,1]);assert.equal(new TextDecoder().decode(new Uint8Array(last.slice(4))),'fixture-token');
 assert.ok(payloadRef.every(byte=>byte===0));
 await client.setKey(1,'');assert.deepEqual(last,[0,0x8b,5,1]);
 for(const [field,value] of [[4,'key'],[0,'bad:name'],[1,'bad\nkey'],[2,'x'.repeat(257)]])await assert.rejects(client.setKey(field,value));
 assert.throws(()=>parseQuartermaster(encode({...status,token:'must-not-return'}),17));
 assert.equal(parseQuartermaster(encode({...status,upload_supported:true}),17).upload_supported,true);
 const failed=createQuartermasterClient({command:async(_c,_o,payload)=>{payloadRef=payload;throw Error('offline');}});
 await assert.rejects(failed.setKey(2,'fixture-key'));assert.ok(payloadRef.every(byte=>byte===0));
});

test('home navigation leaves a running drive active; key cancellation clears the form',async()=>{
 const previous=globalThis.document,dialog=new Element(),commands=[],waiters=[];
 globalThis.document={createElement:()=>dialog,body:{append(){}}};
 const link=new EventTarget();link.command=async(_category,op,payload)=>{
  commands.push([op,...payload]);
  if(op===0x8c&&payload[0]===17)return encode({version:1,present:0,available:1,sites:0,upload_supported:false});
  return encode({...state,active:1,running:1,owner:0});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  for(const name of ['Wardrive','Recon','Logs','Radio','Hardware','Settings','Stats','Node']){
   dialog.querySelector('[data-nav="'+name+'"]').onclick();
   assert.equal(dialog.querySelector('[data-pane="'+name+'"]').hidden,false);
   dialog.querySelector('[data-home-back]').onclick();
  }
  dialog.querySelector('[data-key-value]').value='fixture-secret';dialog.querySelector('[data-home-back]').onclick();
  assert.equal(dialog.querySelector('[data-key-value]').value,'');
  assert.ok(commands.every(([op])=>op!==0x8b));dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});

test('key form saves, confirms removal and clears failed drafts without stopping a drive',async()=>{
 const previous=globalThis.document,dialog=new Element(),commands=[],waiters=[];
 globalThis.document={createElement:()=>dialog,body:{append(){}}};
 let present=0,fail=false;
 const keyState=()=>({version:1,present,available:1,sites:present?1:0,upload_supported:false});
 const link=new EventTarget();link.command=async(_category,op,payload)=>{
  commands.push([op,...payload]);
  if(op===0x8b&&payload[0]===5){
   if(fail)throw Error('fixture-secret must not reach the UI');
   present=payload.length>2?4:0;return encode(keyState());
  }
  if(op===0x8c&&payload[0]===17)return encode(keyState());
  return encode({...state,active:1,running:1,owner:0});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  dialog.querySelector('[data-nav="Settings"]').onclick();
  dialog.querySelector('[data-key-field]').value='2';dialog.querySelector('[data-key-value]').value='fixture-secret';
  await dialog.querySelector('[data-key-save]').onclick();assert.equal(present,4);
  assert.equal(dialog.querySelector('[data-key-value]').value,'');assert.match(dialog.querySelector('[data-key-result]').textContent,/saved/);
  await dialog.querySelector('[data-key-remove]').onclick();assert.equal(present,4);
  await dialog.querySelector('[data-key-remove]').onclick();assert.equal(present,0);
  fail=true;dialog.querySelector('[data-key-value]').value='fixture-secret';
  await dialog.querySelector('[data-key-save]').onclick();assert.equal(dialog.querySelector('[data-key-value]').value,'');
  assert.doesNotMatch(dialog.querySelector('[data-key-result]').textContent,/fixture-secret/);
  assert.ok(commands.every(([op,action])=>op!==0x8b||action===5));
  link.dispatchEvent(new Event('disconnected'));await done;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});

test('unavailable key storage does not freeze live drive status',async()=>{
 const previous=globalThis.document,dialog=new Element(),waiters=[];
 globalThis.document={createElement:()=>dialog,body:{append(){}}};
 const link=new EventTarget();link.command=async(_category,op,payload)=>{
  if(op===0x8c&&payload[0]===17)throw Error('Key storage unavailable');
  return encode({...state,active:1,running:1,owner:0,wifi_unique:6});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  assert.equal(dialog.querySelector('[data-counts]').textContent,'6 / 0');
  assert.match(dialog.querySelector('[data-key-status]').textContent,/unavailable/);
  assert.equal(dialog.querySelector('[data-key-save]').disabled,true);
  dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});


const uploadState={version:1,busy:0,listing:0,more:0,cursor:0,list_error:0,owner:1,file_id:0,total:0,site:0,state:0,error:0,sent:0,http:0,receipt:'',logs:[{id:0x12345678,bytes:1024,modified:1800000000}]};
test('saved-log upload contract validates limits and encodes list/start/cancel',async()=>{
 const calls=[];const client=createQuartermasterClient({command:async(c,o,p)=>{calls.push([c,o,...p]);return encode(uploadState);}});
 await client.upload('list',0x12345678);await client.upload('start',0x12345678,2);await client.upload('cancel');
 assert.deepEqual(calls,[[0,0x8b,6,0x78,0x56,0x34,0x12],[0,0x8b,7,2,0x78,0x56,0x34,0x12],[0,0x8b,8]]);
 for(const change of [{sent:1,total:0},{site:3},{receipt:'<b>'},{http:20},{logs:Array(5).fill(uploadState.logs[0])},{state:9},{error:99}])assert.throws(()=>parseQuartermaster(encode({...uploadState,...change}),18));
 for(const args of [['bad'],['start',-1,0],['start',1,3]])await assert.rejects(client.upload(...args));
});
test('Companion selects a saved log, confirms upload, keeps live drive status and cancels only its upload',async()=>{
 const previous=globalThis.document,dialog=new Element(),waiters=[],commands=[];
 globalThis.document={createElement:name=>name==='dialog'?dialog:new Element(),body:{append(){}}};
 let upload={...uploadState},failStatus=false,observations=10;
 const link=new EventTarget();link.command=async(_c,op,payload)=>{
  commands.push([op,...payload]);
  if(op===0x8b&&payload[0]===7)upload={...upload,busy:1,state:3,total:1024,sent:512,site:payload[1],file_id:0x12345678};
  if(op===0x8b&&payload[0]===8)upload={...upload,busy:0,state:8};
  if((op===0x8c&&payload[0]===18)||(op===0x8b&&payload[0]>=6)){if(failStatus)throw Error('offline');return encode(upload);}
  if(op===0x8c&&payload[0]===17)return encode({version:1,present:15,available:1,sites:3,upload_supported:true});
  return encode({...state,active:1,running:1,owner:0,observations:observations++,wifi_unique:observations});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  dialog.querySelector('[data-nav="Logs"]').onclick();
  dialog.querySelector('[data-logs]').children[0].onclick();dialog.querySelector('[data-upload-site]').value='2';
  await dialog.querySelector('[data-upload-start]').onclick();assert.ok(!commands.some(([op,a])=>op===0x8b&&a===7));
  await dialog.querySelector('[data-upload-start]').onclick();assert.ok(commands.some(([op,a,site])=>op===0x8b&&a===7&&site===2));
  assert.equal(dialog.querySelector('[data-upload-progress]').value,50);
  dialog.querySelector('[data-home-back]').onclick();failStatus=true;
  const previousCounts=dialog.querySelector('[data-counts]').textContent;for(const resolve of waiters.splice(0))resolve();await turn();
  assert.notEqual(dialog.querySelector('[data-counts]').textContent,previousCounts);assert.match(dialog.querySelector('[data-upload-error]').textContent,/remains live/);
  failStatus=false;await dialog.querySelector('[data-upload-cancel]').onclick();assert.equal(upload.state,8);
  assert.ok(commands.every(([op,a])=>op!==0x8b||a>=6));dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});

const lora={version:1,state:0,owner:2,count:0,message:'Off',frequency_hz:915000000,dropped:0,profile:0,preset:'Raw 915 SF7',bandwidth_khz:125,sf:7,packets:0,errors:0,malformed:0};
const sdr={tune_step_hz:100000,manual_gain:0,gain_tenth_db:0,version:1,state:0,owner:2,count:0,message:'Off',frequency_hz:100100000,dropped:0,mode:0,sample_rate:1024000,blocks:0,crc_errors:0,messages:0,peak_dbfs:-120,peak_offset_hz:0,spectrum:Array(64).fill(0)};
test('receiver pages validate ownership, bounded spectrum, packet bytes and aircraft',()=>{
 assert.deepEqual(parseQuartermaster(encode(lora),19),lora);assert.deepEqual(parseQuartermaster(encode(sdr),20),sdr);
 for(const bad of [{...lora,owner:4},{...lora,count:5},{...lora,profile:5}])assert.throws(()=>parseQuartermaster(encode(bad),19));
 assert.throws(()=>parseQuartermaster(encode({...sdr,spectrum:Array(65).fill(0)}),20));assert.throws(()=>parseQuartermaster(encode({...sdr,spectrum:Array(64).fill(101)}),20));
 const packet={version:1,present:1,received_ms:1000,frequency_hz:915000000,source:1,destination:2,packet_id:3,type:0,length:1,protocol:0,header_valid:0,bytes:'2a',rssi:-70,snr:8};
 assert.deepEqual(parseQuartermaster(encode(packet),21),packet);assert.throws(()=>parseQuartermaster(encode({...packet,bytes:'<img>'}),21));
 const aircraft={has_position:0,seen_age_ms:0,version:1,present:1,icao:0x40621d,messages:1,has_altitude:1,altitude_ft:38000,callsign:'TEST'};
 const position={...aircraft,has_position:1,latitude:52.257202,longitude:3.919373,position_age_ms:1000};
 assert.deepEqual(parseQuartermaster(encode(position),25),position);
 for(const invalid of [{latitude:91},{longitude:-181},{position_age_ms:15001},{latitude:null},{has_position:2}])assert.throws(()=>parseQuartermaster(encode({...position,...invalid}),25));
 for(const invalid of [{manual_gain:2},{gain_tenth_db:497},{tune_step_hz:123}])assert.throws(()=>parseQuartermaster(encode({...sdr,...invalid}),20));
 assert.deepEqual(parseQuartermaster(encode(aircraft),40),aircraft);assert.throws(()=>parseQuartermaster(encode({...aircraft,icao:0x1000000}),40));
});
test('receiver commands use the shared Host Link route with strict action bounds',async()=>{
 const calls=[];const client=createQuartermasterClient({command:async(category,operation,payload)=>{calls.push([category,operation,...payload]);return encode(payload[0]===9&&payload[1]>=3?sdr:lora);}});
 for(let action=0;action<11;action++)await client.radio(action);await client.stopRadios();
 assert.deepEqual(calls[3],[0,0x8b,9,3]);assert.deepEqual(calls[11],[0,0x8b,10]);
 await assert.rejects(client.radio(11));await assert.rejects(client.radio(-1));await assert.rejects(client.status(43));
});
test('receiver navigation, stop ownership and disconnect leave drive polling available',async()=>{
 const previous=globalThis.document,dialog=new Element(),calls=[],waiters=[];
 globalThis.document={createElement:()=>new Element(),body:{append(){}}};globalThis.document.createElement=name=>name==='dialog'?dialog:new Element();
 let radio={...lora,state:2,owner:1,packets:5};
 const link=new EventTarget();link.command=async(category,operation,payload)=>{
  calls.push([operation,...payload]);
  if(operation===0x8b&&payload[0]===10){radio={...radio,owner:2,state:0};return encode(radio);}
  if(operation===0x8b&&payload[0]===9){radio={...radio,owner:2,state:0};return encode(radio);}
  if(payload[0]===19)return encode(radio);if(payload[0]===20)return encode(sdr);
  if(payload[0]===17)return encode({version:1,present:0,available:1,sites:0,upload_supported:true});
  return encode({...state,owner:0,active:1,running:1});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  dialog.querySelector('[data-nav="Radio"]').onclick();assert.equal(dialog.querySelector('[data-radio="1"]').disabled,false);
  assert.match(dialog.querySelector('[data-lora-status]').textContent,/Receiving/);
  dialog.querySelector('[data-home-back]').onclick();assert.ok(!calls.some(call=>call[0]===0x8b));
  dialog.querySelector('[data-close]').onclick();assert.ok(!dialog.closed);
  for(const resolve of waiters.splice(0))resolve();await turn();await done;
  assert.ok(calls.some(call=>call[0]===0x8b&&call[1]===10));assert.ok(!calls.some(call=>call[0]===0x8b&&call[1]===1));
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});

test('theme and node controls share strict Host Link contracts',async()=>{
 const theme={version:1,theme:2,name:'Light'};
 const node={version:1,kind:0,state:2,active:1,owner:1,channel:0,pending:0,observed:1,sent:0,persisted:0,rejected:0,dropped:0,invalid:0,radio_errors:0,message:'Choose core',cores:[{address:'02:00:00:00:00:01',rssi:-45}]};
 assert.deepEqual(parseQuartermaster(encode(theme),41),theme);
 assert.throws(()=>parseQuartermaster(encode({...theme,theme:5}),41));
 assert.deepEqual(parseQuartermaster(encode(node),42),node);
 assert.throws(()=>parseQuartermaster(encode({...node,pending:9}),42));
 assert.throws(()=>parseQuartermaster(encode({...node,cores:Array(5).fill(node.cores[0])}),42));
 const calls=[],client=createQuartermasterClient({command:async(cat,op,payload)=>{calls.push([cat,op,...payload]);return encode(payload[0]===11?theme:node);}});
 await client.theme(2);await client.node(0,0);await client.node(2,0);await client.node(1,0);
 assert.deepEqual(calls,[[0,0x8b,11,2],[0,0x8b,12,0,0],[0,0x8b,12,2,0],[0,0x8b,12,1,0]]);
 await assert.rejects(client.theme(5));await assert.rejects(client.node(2,4));await assert.rejects(client.node(1,1));
});

test('theme choice recolors the live Companion dialog without stopping a drive',async()=>{
 const previous=globalThis.document,dialog=new Element(),waiters=[],calls=[];let theme=1;
 globalThis.document={createElement:()=>dialog,body:{append(){}}};
 const link=new EventTarget();link.command=async(_category,op,payload)=>{
  calls.push([op,...payload]);
  if(op===0x8b&&payload[0]===11){theme=payload[1];return encode({version:1,theme,name:['Follow system','Dark','Light','BWM','WDGWars'][theme]});}
  if(op===0x8c&&payload[0]===41)return encode({version:1,theme,name:['Follow system','Dark','Light','BWM','WDGWars'][theme]});
  if(op===0x8c&&payload[0]===17)return encode({version:1,present:0,available:1,sites:0,upload_supported:true});
  return encode({...state,active:1,running:1,owner:0});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  assert.equal(dialog.style['--qm-bg'],'#04070a');
  dialog.querySelector('[data-nav="Settings"]').onclick();dialog.querySelector('[data-theme]').value='2';
  await dialog.querySelector('[data-theme-save]').onclick();assert.equal(dialog.style['--qm-bg'],'#f6f7f4');assert.equal(dialog.dataset.qmTheme,'2');
  dialog.querySelector('[data-theme]').value='0';await dialog.querySelector('[data-theme-save]').onclick();assert.equal(dialog.style['--qm-bg'],undefined);
  assert.ok(calls.every(([op,action])=>op!==0x8b||action===11));
  dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});

test('Biscuit control pairs, reports without invented persistence, and stops only its owner',async()=>{
 const previous=globalThis.document,dialog=new Element(),waiters=[],calls=[];
 globalThis.document={createElement:()=>new Element(),body:{append(){}}};
 globalThis.document.createElement=name=>name==='dialog'?dialog:new Element();
 let node={version:1,kind:1,state:0,active:0,owner:2,channel:0,pending:0,observed:0,sent:0,persisted:0,rejected:0,dropped:0,invalid:0,radio_errors:0,message:'Off',cores:[]};
 const link=new EventTarget();link.command=async(_category,op,payload)=>{
  calls.push([op,...payload]);
  if(op===0x8b&&payload[0]===12){
   if(payload[1]===0){assert.equal(payload[2],1);node={...node,state:2,active:1,owner:1,message:'Select your Biscuit manager',cores:[{address:'02:00:00:00:00:01',rssi:-42}]};}
   if(payload[1]===2)node={...node,state:4,observed:12,sent:12,message:'Passive scan / manager supplies GPS'};
   if(payload[1]===1)node={...node,state:0,active:0,owner:2,message:'Stopped'};
   return encode(node);
  }
  if(payload[0]===42)return encode(node);
  if(payload[0]===41)return encode({version:1,theme:0,name:'Follow system'});
  if(payload[0]===17)return encode({version:1,present:0,available:1,sites:0,upload_supported:true});
  return encode({...state,active:0,running:0,owner:2});
 };
 try{
  const done=showQuartermaster(link,{wait:()=>new Promise(resolve=>waiters.push(resolve))});await turn();
  dialog.querySelector('[data-nav="Node"]').onclick();
  await dialog.querySelector('[data-biscuit-start]').onclick();await turn();
  assert.equal(dialog.querySelector('[data-node-pair]').disabled,false);
  assert.equal(dialog.querySelector('[data-biscuit-start]').disabled,true);
  await dialog.querySelector('[data-node-pair]').onclick();await turn();
  assert.match(dialog.querySelector('[data-node-status]').textContent,/Biscuit:/);
  assert.match(dialog.querySelector('[data-node-counts]').textContent,/Storage: check Biscuit log/);
  assert.doesNotMatch(dialog.querySelector('[data-node-counts]').textContent,/Saved by core/);
  dialog.querySelector('[data-home-back]').onclick();assert.equal(node.active,1);
  await dialog.querySelector('[data-node-stop]').onclick();await turn();assert.equal(node.active,0);
  assert.ok(!calls.some(call=>call[0]===0x8b&&call[1]!==12));
  dialog.querySelector('[data-close]').onclick();await done;
 }finally{globalThis.document=previous;for(const resolve of waiters)resolve();}
});

test('console-owned drive is read-only and closing its Companion view sends no mutation',async()=>{
 assert.equal(parseQuartermaster(encode({...state,active:1,owner:3})).owner,3);
 assert.equal(parseQuartermaster(encode({...lora,owner:3}),19).owner,3);
 assert.equal(parseQuartermaster(encode({...sdr,owner:3}),20).owner,3);
 assert.equal(parseQuartermaster(encode({...uploadState,owner:3}),18).owner,3);
 assert.throws(()=>parseQuartermaster(encode({...state,owner:2})));
 assert.throws(()=>parseQuartermaster(encode({...state,owner:4})));
 const commands=await modal({owner:3});assert.ok(commands.every(([op])=>op!==0x8b));
});
