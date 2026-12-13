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


import assert from 'node:assert/strict';
import {randomUUID} from 'node:crypto';
import {readFileSync} from 'node:fs';
import {surveySoak} from './webui_survey_soak.mjs';
import {screenSoak} from './webui_screen_soak.mjs';
import {storageTestSuite} from './webui_storage_test.mjs';
import {packetMonitorSuite} from './webui_packet_monitor.mjs';
import {sdCaptureSuite,validateCaptureDuration} from './webui_sd_capture.mjs';
import {batteryTerminalEvidence} from './webui_terminal_evidence.mjs';
const help=`Usage: node tools/host_link/webui_acceptance.mjs --host HOST --username USER [--suite read|reconnect|safe-actions|error-actions|file-lifecycle|motion|audio|survey-soak|packet-monitor|sd-capture|screen-soak|storage-test|settings|player] [--capture-ms MS]
Password: HIGHBOY_WEB_PASSWORD environment variable (never logged).
Default suite: read. Action suites run twice and require the relevant fixtures.
--suite reconnect immediately closes/reopens the same client three times and reads device state.
--suite safe-actions creates/removes scratch SD files, runs print-only Lua/JS,
  checks permission denial/stale approval, and starts/stops IR/Sub-GHz receive
  and spectrum. No RF transmission.
--suite error-actions checks invalid requests, missing files and scratch Lua/JS syntax errors,
  then verifies subsequent commands still work. No radio transmission or configuration changes.
--suite file-lifecycle tests empty/multi-chunk files, cancellation and shorter overwrite in a disposable directory.
--suite survey-soak runs three finite Wi-Fi survey passes and checks the link after each.
--suite screen-soak validates complete live frames over three 30-second rounds and closes the session.
--suite storage-test completes, cancels and repeats the native 1 MiB microSD benchmark.
--suite packet-monitor runs two current-channel monitor rounds without recording.
--suite sd-capture records two short beacon captures to microSD and validates retained PCAPs.
  --capture-ms sets each recording to 1000–10000 ms (default 1000); sd-capture only.
--suite settings changes and restores display brightness, volume, LED brightness, UI sounds and haptic intensity.
--suite player uploads a temporary silent WAV, tests play/pause/resume/seek/stop twice, then removes it.
--suite motion starts/stops the IMU. --suite audio uses microphone and speaker.
Output: JSON Lines; exit 1 on any failure. No reconnect/retry after session loss.`;
const options={suite:'read'};
for(let i=2;i<process.argv.length;i++){
 const key=process.argv[i];
 if(key==='--help'){console.log(help);process.exit(0);}
 if(!['--host','--username','--suite','--capture-ms'].includes(key)||!process.argv[i+1]||process.argv[i+1].startsWith('--'))throw Error(help);
 options[key.slice(2)]=process.argv[++i];
}
if(!options.host||!options.username||!process.env.HIGHBOY_WEB_PASSWORD)throw Error(help);
if(!['read','reconnect','safe-actions','error-actions','file-lifecycle','motion','audio','survey-soak','packet-monitor','sd-capture','screen-soak','storage-test','settings','player'].includes(options.suite))throw Error(help);
if(options['capture-ms']!==undefined){
 if(options.suite!=='sd-capture'||!/^\d+$/.test(options['capture-ms']))throw Error('--capture-ms requires sd-capture and integer milliseconds');
 options.captureMs=validateCaptureDuration(Number(options['capture-ms']));
}
const base=new URL(options.host.includes('://')?options.host:'http://'+options.host);
if(!['http:','https:'].includes(base.protocol)||base.username||base.password||base.pathname!=='/'||base.search||base.hash)throw Error('Host must be an HTTP(S) origin without credentials or path.');
const load=name=>import(new URL('../../firmware_c5/components/Applications/companion_web/src/'+name+'.mjs',import.meta.url));
const {Connection}=await load('connection');
const {TerminalLog}=await load('terminal_log');
const {webLoginKey,parseWebUsername}=await load('web_account');
const {parseFirmwareState}=await load('c5_status');
const {parseBattery}=await load('battery');
const {parseDiagnostics,parseBootMap,parseLastCrash}=await load('diagnostics');
const {parseIdentity}=await load('identity');
const {parseStorageInfo}=await load('storage_info');
const {parseFlashInfo}=await load('flash_info');
const {parseSubGHzConfig}=await load('subghz_config');
const {saveSettings}=await load('settings_queue');
const {parseBluetoothPreset}=await load('bluetooth_config');
const {parseWifiIdentity,parseHotspotStatus,parseBluetoothIdentity}=await load('radios');
const {parseChargeLimits}=await load('charge_limits');
const {parseLEDColors}=await load('led_colors');
const {parseScriptStatus}=await load('script_status');
const {uploadFile,downloadFile,listPage,listPageInfo}=await load('files');
const {parseSpectrumStatus}=await load('spectrum');
const {parseMotion}=await load('motion');
const {parseAudioSpectrum}=await load('audio_spectrum');
const {parseSpeakerStatus}=await load('speaker');
const realFetch=globalThis.fetch;
globalThis.fetch=(url,options)=>realFetch(new URL(url,base),options);
const link=new Connection(),enc=new TextEncoder();
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms)),wait=delay;
let failures=0,passed=0,suiteClosedSession=false;
const terminalLog=new TerminalLog();
link.addEventListener('log',event=>terminalLog.append(event.detail.payload));
link.addEventListener('disconnected',()=>terminalLog.endSession());
async function settingsSuite(){
 for(const section of [0,1,3,7,9]){
  await test('settings save/readback/restore section '+section,async()=>{
   const original=await link.command(0,0x4b,Uint8Array.of(section));
   const expectedSize=section===0?5:section===1?2:1;
   assert.equal(original.length,expectedSize);
   console.log(JSON.stringify({section,original:[...original]}));
   const changed=original.slice();
   changed[0]=section===7?(original[0]?0:1):(original[0]>=60?50:60);
   try{
    await saveSettings(link,section,changed);
    assert.deepEqual(await link.command(0,0x4b,Uint8Array.of(section)),changed);
    parseIdentity(await link.command(0,0x79));
    assert.deepEqual(await link.command(0,0x4b,Uint8Array.of(section)),changed);
   }finally{
    assert(link.connected,'Disconnected: cannot restore settings section '+section);
    await saveSettings(link,section,original);
    assert.deepEqual(await link.command(0,0x4b,Uint8Array.of(section)),original);
    console.log(JSON.stringify({section,restored:true}));
   }
  });
  if(!link.connected)break;
 }
}
async function test(name,fn){
 if(!link.connected)throw Error('Session lost; remaining actions were not tested.');
 try{await fn();assert(link.connected,'Session disconnected');passed++;console.log(JSON.stringify({name,ok:true}));}
 catch(error){failures++;console.log(JSON.stringify({name,ok:false,error:error.message}));if(!link.connected)throw Error('Session lost; remaining actions were not tested.');}
}
async function read(name,category,op,parser,payload){await test(name,async()=>parser(await link.command(category,op,payload)));}
async function cleanup(category,op,payload){
 if(!link.connected){console.log(JSON.stringify({cleanup:'delegated to firmware disconnect cleanup',category,op}));return;}
 try{await link.command(category,op,payload);}
 catch(error){await link.close();throw Error('Cleanup failed; session ended: '+error.message);}
}
async function playerSuite(){
 const rate=16000,duration=20000,headerBytes=44,sampleBytes=2;
 const bytes=new Uint8Array(headerBytes+rate*duration/1000*sampleBytes),view=new DataView(bytes.buffer);
 const tag=(offset,text)=>bytes.set(enc.encode(text),offset);
 tag(0,'RIFF');view.setUint32(4,bytes.length-8,true);tag(8,'WAVE');tag(12,'fmt ');
 view.setUint32(16,16,true);view.setUint16(20,1,true);view.setUint16(22,1,true);
 view.setUint32(24,rate,true);view.setUint32(28,rate*sampleBytes,true);
 view.setUint16(32,sampleBytes,true);view.setUint16(34,16,true);tag(36,'data');
 view.setUint32(40,bytes.length-headerBytes,true);
 const path='/sdcard/hb_player_'+randomUUID()+'.wav';
 const status=async()=>{
  const raw=await link.command(10,0x13);assert.equal(raw.length,18);
  assert(raw[0]<=1&&raw[1]<=1,'Invalid playback flags');
  const data=new DataView(raw.buffer,raw.byteOffset,raw.byteLength);
  const state={active:!!raw[0],paused:!!raw[1],position:data.getUint32(2,true),duration:data.getUint32(6,true),rate:data.getUint32(10,true),error:data.getUint32(14,true)};
  assert.equal(state.error,0,'Player reported a device error');return state;
 };
 const until=async predicate=>{
  const deadline=Date.now()+10000;let state;
  do{state=await status();if(predicate(state))return state;await wait(100);}while(Date.now()<deadline);
  throw Error('Player state deadline: '+JSON.stringify(state));
 };
 let uploaded=false;
 try{
  assert(!(await status()).active,'Existing playback must be stopped before this test');
  uploaded=true;
  await uploadFile(link,path,new Blob([bytes]),()=>{},()=>false);
  for(let round=0;round<2;round++){
   await link.command(10,0x10,enc.encode(path));
   const playing=await until(state=>state.active&&state.position>0);
   assert.equal(playing.duration,duration);assert.equal(playing.rate,rate);
   await link.command(10,0x12,Uint8Array.of(1));
   const paused=await until(state=>state.active&&state.paused);
   await wait(300);const held=await status();assert(held.active&&held.paused);
   assert.equal(held.position,paused.position,'Position advanced while paused');
   const seek=new Uint8Array(4);new DataView(seek.buffer).setUint32(0,10000,true);
   await link.command(10,0x14,seek);
   await link.command(10,0x12,Uint8Array.of(0));
   const resumed=await until(state=>state.active&&!state.paused&&state.position>=10000);
   await link.command(10,0x11);await until(state=>!state.active);
   parseFirmwareState(await link.command(0,0x46));
   console.log(JSON.stringify({suite:'player',round,playing,paused,resumed,stopped:true}));
  }
 }finally{
  if(uploaded&&link.connected){
   await cleanup(10,0x11);
   await until(state=>!state.active);
   await cleanup(0,0x44,enc.encode(path));
  }else if(uploaded)console.log(JSON.stringify({suite:'player',retainedScratch:path,cleanup:'session disconnected; firmware stops playback'}));
 }
}
async function readSuite(){
 await read('device state',0,0x46,parseFirmwareState);
 await read('radio status',0,2,bytes=>assert(bytes.length>=4));
 await read('battery',0,0x65,parseBattery);
 await read('diagnostics',0,0x61,parseDiagnostics);
 await read('boot stages',0,0x62,parseBootMap);
 await read('last crash metadata',0,0x63,parseLastCrash);
 await read('identity',0,0x79,parseIdentity);
 await read('microSD capacity',0,0x74,parseStorageInfo);
 await read('flash capacity',0,0x74,parseFlashInfo,Uint8Array.of(1));
 await test('microSD root listing',async()=>{assert(Array.isArray(await listPage(link,'/sdcard')));});
 await test('flash assets listing',async()=>{assert(Array.isArray(await listPage(link,'/assets')));});
 for(const path of ['/sdcard','/assets'])await test('directory end metadata '+path,async()=>{
  let skip=0,hasMore=true,pages=0;
  while(hasMore){
   assert(++pages<=100,'Directory exceeded the bounded acceptance traversal.');
   const page=await listPageInfo(link,path,skip);
   assert(page.entries.length||!page.hasMore,'Directory cursor cannot advance.');
   skip+=page.entries.length;hasMore=page.hasMore;
  }
  const end=await listPageInfo(link,path,skip);
  assert.deepEqual(end,{entries:[],hasMore:false});
 });
 for(const section of [0,1,3,4,5,6,7,9]){
  await read('settings section '+section,0,0x4b,bytes=>{
   if(section===5){parseLEDColors(bytes);return;}
   if(section===6){parseChargeLimits(bytes);return;}
   const sizes={0:5,1:2,3:1,4:1,7:1,9:1};assert.equal(bytes.length,sizes[section]);
   if(section===0){assert(bytes[0]<=100);assert([1,2].includes(bytes[1]));assert(bytes[4]<=1);}
   if(section===1){assert(bytes[0]<=100&&bytes[1]<=1);}
   if(section===3)assert(bytes[0]<=100);
   if(section===4||section===7)assert(bytes[0]<=1);
   if(section===9)assert(bytes[0]>=20&&bytes[0]<=100);
  },Uint8Array.of(section));
 }
 await read('Sub-GHz configuration',9,0x13,parseSubGHzConfig);
 await read('Bluetooth preset',2,0x7d,parseBluetoothPreset);
 await read('Bluetooth identity',2,0x53,parseBluetoothIdentity);
 for(const iface of [0,1])await read('Wi-Fi interface '+iface,1,0x4f,parseWifiIdentity,Uint8Array.of(iface));
 await read('hotspot status',1,0x65,parseHotspotStatus);
 await read('script status',0,0x5e,parseScriptStatus);
 await read('Web account read',0,0x89,parseWebUsername);
 await read('console policy',0,0x48,bytes=>assert(bytes.length>=2));
 await test('terminal battery',async()=>{
  terminalLog.clear();
  await link.command(0,0x47,new TextEncoder().encode('battery'));
  await delay(1000);
  const counts=batteryTerminalEvidence(terminalLog);
  console.log(JSON.stringify({name:'terminal battery layout',...counts}));
 });
 await test('terminal unknown command rejects without disconnect',async()=>{
  let rejected=false;
  try{await link.command(0,0x47,new TextEncoder().encode('highboy_unknown_read_check'));}
  catch(error){assert.match(error.message,/Operation failed \(status /);rejected=true;}
  assert(rejected,'Unknown console command returned success');
 });
 await read('device state after terminal',0,0x46,parseFirmwareState);
}
async function scriptConsentCheck(ext) {
 const name='hb_consent_'+randomUUID()+'.'+ext,path='/sdcard/scripts/'+name;
 const comment=ext==='lua'?'--':'//';
 const notice=readFileSync(new URL(import.meta.url),'utf8').split('\n\n')[0].replace(/^\/\//gm,comment);
 const source=comment+' @caps 0x20\n'+notice+'\nprint("HB_CONSENT_EXECUTED")';
 const status=()=>link.command(0,0x5e).then(parseScriptStatus);
 const decision=(generation,allow)=>{
  const payload=new Uint8Array(5);
  new DataView(payload.buffer).setUint32(0,generation,true);payload[4]=allow?1:0;
  return link.command(0,0x60,payload);
 };
 const waitState=async predicate=>{
  const deadline=Date.now()+5000;let state;
  do{state=await status();if(predicate(state))return state;await wait(100);}while(Date.now()<deadline);
  assert.fail('Interpreter state did not settle: '+state.status);
 };
 try {
  await uploadFile(link,path,new Blob([source]),()=>{},()=>false);
  await link.command(0,0x5d,enc.encode(name));
  const first=await waitState(state=>state.consent);
  assert.equal(first.caps,0x20);assert.equal(first.name,name);assert.doesNotMatch(first.output,/HB_CONSENT_EXECUTED/);
  await decision(first.generation,false);
  const denied=await waitState(state=>!state.running&&!state.consent);
  assert.doesNotMatch(denied.output,/HB_CONSENT_EXECUTED/);
  await link.command(0,0x5d,enc.encode(name));
  const second=await waitState(state=>state.consent);
  assert.notEqual(second.generation,first.generation);
  await assert.rejects(()=>decision(first.generation,true),/Operation failed \(status /);
  const unchanged=await status();assert(unchanged.consent);assert.equal(unchanged.generation,second.generation);
  assert.doesNotMatch(unchanged.output,/HB_CONSENT_EXECUTED/);
  await decision(second.generation,true);
  const finished=await waitState(state=>!state.running&&!state.consent);
  assert.equal(finished.status,'Completed');assert.match(finished.output,/HB_CONSENT_EXECUTED/);
 } finally {
  await cleanup(0,0x5f);await cleanup(0,0x44,enc.encode(path));
 }
}
async function safeSuite(){
for(let i=0;i<2;i++){
await test('file roundtrip '+i,async()=>{const path='/sdcard/hb_accept_'+randomUUID()+'.txt',bytes=enc.encode('Highboy WebUI transfer integrity '+i);try{await uploadFile(link,path,new Blob([bytes]),()=>{},()=>false);const received=await downloadFile(link,path,bytes.length,()=>{},()=>false);assert.deepEqual(new Uint8Array(await received.arrayBuffer()),bytes);}finally{await cleanup(0,0x44,enc.encode(path));}});
for(const [ext,code]of[['lua','print("HB_ACCEPT_LUA")'],['js','print("HB_ACCEPT_JS");']])await test(ext+' interpreter '+i,async()=>{const name='hb_accept_'+randomUUID()+'.'+ext,path='/sdcard/scripts/'+name;try{await uploadFile(link,path,new Blob([code]),()=>{},()=>false);await link.command(0,0x5d,enc.encode(name));let state;const deadline=Date.now()+10000;do{await wait(250);state=parseScriptStatus(await link.command(0,0x5e));assert(!state.consent,'unexpected permission request');if(!state.running)break;}while(Date.now()<deadline);assert(!state.running,'script timeout');assert.match(state.output,/HB_ACCEPT_/);}finally{await cleanup(0,0x5f);await cleanup(0,0x44,enc.encode(path));}});
for(const ext of ['lua','js'])await test(ext+' permission denial and stale approval '+i,()=>scriptConsentCheck(ext));
for(const mode of[1,2])await test('IR receive mode '+mode+' round '+i,async()=>{try{await link.command(8,3,Uint8Array.of(mode));await wait(1200);}finally{await cleanup(8,4);}});
for(const mode of[0,1,2])await test('SubGHz receive mode '+mode+' round '+i,async()=>{try{await link.command(9,1,Uint8Array.of(mode));await wait(1200);}finally{await cleanup(9,3);}});
await test('spectrum '+i,async()=>{const data=new Uint8Array(9),v=new DataView(data.buffer);v.setUint32(0,433920000,true);v.setUint32(4,2000000,true);try{await link.command(9,6,data);await wait(2000);const state=parseSpectrumStatus(await link.command(9,0x12));assert.equal(state.error,0);assert(state.polling);}finally{await cleanup(9,8);}});
}
}
async function errorSuite(){
 const rejected=async work=>{
  await assert.rejects(work,/Operation failed \(status /);
  parseFirmwareState(await link.command(0,0x46));
 };
 await test('invalid scanner request retains connection',()=>rejected(()=>link.command(1,0x70,Uint8Array.of(255,0,0,0,0,0))));
 await test('invalid scanner cursor retains connection',()=>rejected(()=>link.command(1,0x73,Uint8Array.of(255,255))));
 await test('missing directory retains connection',()=>rejected(()=>listPage(link,'/sdcard/hb_missing_'+randomUUID())));
 for(const ext of ['lua','js']){
  await test(ext+' syntax failure and subsequent recovery',async()=>{
   const name='hb_error_'+randomUUID()+'.'+ext,path='/sdcard/scripts/'+name;
   const run=async source=>{
    await uploadFile(link,path,new Blob([source]),()=>{},()=>false);
    await link.command(0,0x5d,enc.encode(name));
    let state;const deadline=Date.now()+10000;
    do{await wait(250);state=parseScriptStatus(await link.command(0,0x5e));assert(!state.consent);if(!state.running)break;}while(Date.now()<deadline);
    assert(!state.running,'Interpreter did not finish');assert.equal(state.name,name);return state;
   };
   try{
    const failed=await run(ext==='lua'?'local =':'const = ;');
    assert.notEqual(failed.status,'Completed');assert.notEqual(failed.status,'Stopped');
    const recovered=await run('print("HB_ERROR_RECOVERED")'+(ext==='js'?';':''));
    assert.equal(recovered.status,'Completed');assert.match(recovered.output,/HB_ERROR_RECOVERED/);
    await uploadFile(link,path,new Blob([ext==='lua'?'while true do end':'while(true){}']),()=>{},()=>false);
    await link.command(0,0x5d,enc.encode(name));await wait(250);
    assert(parseScriptStatus(await link.command(0,0x5e)).running,'Cancellation fixture was not running');
    await link.command(0,0x5f);
    let stopped;const stopDeadline=Date.now()+5000;
    do{await wait(100);stopped=parseScriptStatus(await link.command(0,0x5e));if(!stopped.running)break;}while(Date.now()<stopDeadline);
    assert(!stopped.running,'Script stop was not confirmed');assert.notEqual(stopped.status,'Completed');
    const afterStop=await run('print("HB_STOP_RECOVERED")'+(ext==='js'?';':''));
    assert.equal(afterStop.status,'Completed');assert.match(afterStop.output,/HB_STOP_RECOVERED/);
    parseFirmwareState(await link.command(0,0x46));
   }finally{await cleanup(0,0x5f);await cleanup(0,0x44,enc.encode(path));}
  });
 }
}
async function fileSuite(){
 await test('multi-chunk file lifecycle and cancellation',async()=>{
  const directory='/sdcard/hb_files_'+randomUUID(),path=directory+'/transfer.bin';
  let created=false,hasFile=false;
  const source=Uint8Array.from({length:128*1024},(_,index)=>(index*31+(index>>>8))&255);
  const upload=bytes=>uploadFile(link,path,new Blob([bytes]),()=>{},()=>false);
  const read=async size=>new Uint8Array(await (await downloadFile(link,path,size,()=>{},()=>false)).arrayBuffer());
  const sizeIs=async expected=>{
   const rows=await listPage(link,directory);assert.equal(rows.length,1);
   assert.equal(rows[0].name,'transfer.bin');assert.equal(rows[0].size,expected);
  };
  try{
   await link.command(0,0x45,enc.encode(directory));created=true;
   await upload(new Uint8Array());hasFile=true;await sizeIs(0);
   await upload(source);await sizeIs(source.length);assert.deepEqual(await read(source.length),source);
   let received=0;
   await assert.rejects(()=>downloadFile(link,path,source.length,count=>{received=count;},()=>received>0),/Download cancelled/);
   assert(received>0&&received<source.length);parseFirmwareState(await link.command(0,0x46));
   const shorter=source.subarray(0,17);await upload(shorter);await sizeIs(shorter.length);assert.deepEqual(await read(shorter.length),shorter);
   let written=0;
   await assert.rejects(()=>uploadFile(link,path,new Blob([source]),count=>{written=count;},()=>written>0),/Upload cancelled/);
   assert(written>0&&written<source.length);await sizeIs(written);assert.deepEqual(await read(written),source.subarray(0,written));
   await upload(new Uint8Array());await sizeIs(0);
   parseFirmwareState(await link.command(0,0x46));
   console.log(JSON.stringify({name:'file lifecycle bytes',roundtrip:source.length,cancelledUpload:written,cancelledDownload:received}));
  }finally{
   if(hasFile)await cleanup(0,0x44,enc.encode(path));
   if(created)await cleanup(0,0x44,enc.encode(directory));
  }
 });
}
async function lifecycle(name,category,start,poll,stop,parse,payload=new Uint8Array(),polls=8){
 for(let round=1;round<=2;round++)await test(name+' '+round,async()=>{
  try{
   const ticket=await link.command(category,start,payload);assert.equal(ticket.length,4);
   let state;
   for(let i=0;i<polls;i++){await delay(250);state=parse(await link.command(category,poll,ticket));assert.equal(state.error,0);}
   assert(state.samples>0||state.sequence>0||state.count>0,'No data produced');
   console.log(JSON.stringify({name,round,samples:state.samples,sequence:state.sequence}));
  }finally{
   if(link.connected){
    try{
    const deadline=Date.now()+15000;let state;
    do{state=parse(await link.command(category,stop));if(!state.pending)break;await delay(250);}while(Date.now()<deadline);
    if(state.pending||state.error){await link.close();throw Error('Cleanup did not complete; session ended.');}
    }catch(error){await link.close();throw error;}
   }else console.log(JSON.stringify({name,round,cleanup:'delegated to firmware disconnect cleanup'}));
  }
 });
}
try{
 const loginKey=await webLoginKey(options.username,process.env.HIGHBOY_WEB_PASSWORD);
 await link.open(loginKey);
 console.log(JSON.stringify({suite:options.suite,host:base.origin,login:true}));
 if(options.suite==='survey-soak'){await surveySoak(link);suiteClosedSession=true;passed++;}
 if(options.suite==='screen-soak'){await screenSoak(link);suiteClosedSession=true;passed++;}
 if(options.suite==='storage-test')await test('native storage lifecycle',()=>storageTestSuite(link));
 if(options.suite==='packet-monitor')await test('packet monitor lifecycle',()=>packetMonitorSuite(link));
 if(options.suite==='sd-capture')await test('SD capture lifecycle',()=>sdCaptureSuite(link,{captureMs:options.captureMs}));
 if(options.suite==='player')await test('Player WAV lifecycle',playerSuite);
 if(options.suite==='reconnect')for(let round=0;round<3;round++){
  await test('immediate reconnect '+round,async()=>{
   await link.close();assert.equal(link.connected,false);
   const start=performance.now();await link.open(loginKey);
   parseFirmwareState(await link.command(0,0x46));
   console.log(JSON.stringify({round,reconnectMs:Math.round(performance.now()-start)}));
  });
 }
 if(options.suite==='read')await readSuite();
 if(options.suite==='settings')await settingsSuite();
 if(options.suite==='safe-actions')await safeSuite();
 if(options.suite==='error-actions')await errorSuite();
 if(options.suite==='file-lifecycle')await fileSuite();
 if(options.suite==='motion')await lifecycle('motion',0,0x7f,0x80,0x81,parseMotion,new Uint8Array(),48);
 if(options.suite==='audio'){
  await lifecycle('microphone spectrum',10,0x24,0x25,0x26,parseAudioSpectrum);
  await lifecycle('speaker melody',10,0x21,0x22,0x23,parseSpeakerStatus,Uint8Array.of(0,0));
 }
}catch(error){failures++;console.log(JSON.stringify({fatal:error.message}));}
finally{
 console.log(JSON.stringify({passed,failures,connected:link.connected,suiteClosedSession}));
 await link.close();globalThis.fetch=realFetch;
}
process.exitCode=failures?1:0;
