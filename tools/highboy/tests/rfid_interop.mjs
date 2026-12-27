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
import {spawn,spawnSync} from 'node:child_process';
import {once} from 'node:events';
import {createInterface} from 'node:readline';
import {readFileSync,writeFileSync,unlinkSync,mkdirSync,rmdirSync} from 'node:fs';
import {listPageInfo} from '../../../firmware_c5/components/Applications/companion_web/src/files.mjs';
import {RfidSession,formatRfidTimer,rfidFileRequest} from '../../../firmware_c5/components/Applications/companion_web/src/rfid_native.mjs';

// Stable IDs at revision d3f89dfe. Frame lengths here refer to the synthetic records below.
// Name, saved bytes, receiver, confirmations, family label, encoded bits.
const formats=[
 ['EM4100',5,'ASK / PSK',3,'EM-Micro',64],
 ['EM4100/32',5,'ASK / PSK',3,'EM-Micro',64],
 ['EM4100/16',5,'ASK / PSK',3,'EM-Micro',64],
 ['Electra',8,'ASK / PSK',3,'Electra',128],
 ['H10301',3,'ASK',3,'HID',96],
 ['Idteck',8,'PSK',6,'IDTECK',64],
 ['Indala26',4,'PSK',6,'Motorola',64],
 ['Indala224',28,'PSK',6,'Motorola',224],
 ['IoProxXSF',4,'ASK',3,'Kantech',64],
 ['AWID',9,'ASK',3,'AWID',96],
 ['FDX-A',5,'ASK',3,'FECAVA',96],
 ['FDX-B',11,'ASK',3,'ISO',128],
 ['HIDProx',6,'ASK',6,'Generic',96],
 ['HIDExt',12,'ASK',3,'Generic',192],
 ['Pyramid',4,'ASK',3,'Farpointe',128],
 ['Viking',4,'ASK',3,'Viking',64],
 ['Jablotron',5,'ASK',3,'Jablotron',64],
 ['Paradox',6,'ASK',3,'Paradox',96],
 ['PAC/Stanley',4,'ASK',3,'PAC / Stanley',128],
 ['Keri',4,'PSK',6,'Keri',64],
 ['Gallagher',8,'ASK',3,'Gallagher',96],
 ['Nexwatch',8,'PSK',6,'Honeywell',96],
 ['Radio Key',6,'ASK',3,'Securakey',64],
 ['GProxII',12,'ASK',3,'Guardall',96],
 ['Noralsy',12,'ASK',3,'Noralsy',96],
 ['InstaFob',8,'ASK',3,'Hillman Group',224],
];

const [volume,scenario]=process.argv.slice(3);
const worker=spawn(process.argv[2],process.argv.slice(3),{stdio:['pipe','pipe','inherit']});
const finished=once(worker,'close');
const lines=createInterface({input:worker.stdout})[Symbol.asyncIterator]();
const link={
 connected:true,
 responseSize:0,
 longestRequest:0,
 async command(category,operation,payload=new Uint8Array()){
  this.longestRequest=Math.max(this.longestRequest,payload.length);
  worker.stdin.write(Buffer.concat([Buffer.from([category,operation,payload.length&255,payload.length>>8]),payload]));
  const {done,value}=await lines.next();
  assert.ok(!done&&/^(?:[a-f0-9]{2})+$/.test(value),'Missing or malformed C fixture response');
  const bytes=Buffer.from(value,'hex');
  if(scenario==='archive-pages'&&bytes[0]===3){
   assert.equal(category,0);assert.equal(operation,0x40);assert.equal(bytes.length,1);
   assert.equal(new TextDecoder().decode(payload.subarray(5)),'/sdcard/lfrfid/Over');
   throw Object.assign(Error('Unsupported filename'),{deviceStatus:bytes[0]});
  }
  if(volume==='--shutdown'&&bytes[0]===1){
   assert.equal(operation,0x20);assert.equal(bytes.length,1);
   throw Object.assign(Error('Busy'),{deviceStatus:bytes[0]});
  }
  assert.equal(bytes[0],0,'Host Link rejected the WebUI request');
  this.responseSize=bytes.length-1;
  return Uint8Array.from(bytes.subarray(1));
 }
};
const session=new RfidSession(link,{isoSummary:true,tuneProgress:true,rawProgress:true,fileDiagnostics:true});
async function run(request,succeeds=true){
 await session.start(request);
 const status=await session.status();
 assert.equal(status.stage,succeeds?7:9);
 assert.equal(status.error===0,succeeds);
 assert.equal(status.active,false);
 assert.equal(session.attempted,false);
 return status;
}

async function checkFullVolume(){
 const catalog=await session.loadCatalog();
 const protocol=0,name='Original.rfid',data=new Uint8Array(catalog[protocol].size);
 const replacement={protocol,data:data.map(()=>1)};
 assert.deepEqual((await run({operation:'load',name})).record,{protocol,data});
 assert.equal((await run({operation:'save',name:'New.rfid',...replacement},false)).error,-1);
 await run({operation:'edit',name,...replacement},false);
 assert.deepEqual((await run({operation:'list'})).files,[name]);
 assert.deepEqual((await run({operation:'load',name})).record,{protocol,data});
 await run({operation:'delete',name});
 await run({operation:'save',name,...replacement});
 assert.deepEqual((await run({operation:'load',name})).record,replacement);
 await run({operation:'delete',name});
 console.log('PASS: full %s keeps the original, removes partial files and accepts a save after space is freed',volume);
}

function reportInput({name,size}){
 const bytes=new Uint8Array(size);
 // Country 531 exercises non-ASCII report text while the national ID stays zero.
 if(name==='FDX-A')bytes.set([0x80,1,2,4,8]);
 if(name==='FDX-B')bytes.set([0x03,0x21,0x80,1,0x80],4);
 return bytes;
}

function expectedLabel(entry){
 const family=formats[entry.id][4];
 return entry.name==='PAC/Stanley'||family.toLowerCase()===entry.name.toLowerCase()?entry.name:family+' '+entry.name;
}
function checkConsole(catalog,reports,layouts,first,last){
 const commands=['rfid catalog'];
 const expected=catalog.map(({id,name,size,ask,psk})=>
  id+': '+name+' ('+size+' bytes, ASK='+Number(ask)+' PSK='+Number(psk)+')');
 commands.push('rfid catalog labels');
 expected.push(...catalog.map(entry=>entry.id+': '+expectedLabel(entry)+' ['+entry.name+']'));
 let ticket=0;
 function checkJob(command,operation,lines){
  commands.push(command,'rfid job');
  ticket++;
  expected.push('RFID ticket '+ticket+' accepted; use rfid job.',
   'ticket='+ticket+' operation='+operation+' stage=7 active=0 error=ESP_OK cleanup=ESP_OK pulses=0 write_submitted=0',
   ...lines);
 }
 for(const entry of catalog){
  for(const [style,expectedName] of nameCases(entry.name)){
   commands.push('rfid name '+(style?style+' ':'')+'"'+entry.name+'"');
   expected.push(expectedName);
  }
  const hex=Buffer.from(reportInput(entry)).toString('hex');
  checkJob('rfid info "'+entry.name+'" '+hex,9,reports[entry.id].split('\n'));
  checkJob('rfid layout "'+entry.name+'"',11,layouts[entry.id].split('\n'));
 }
 checkJob('rfid prepare',15,['Library ready at ./rfid.']);
 checkJob('rfid files',5,[...first,'More files: use rfid files LAST_NAME.rfid']);
 checkJob('rfid files "'+first.at(-1)+'"',5,last);
 checkJob('rfid locate "'+last[0]+'"',16,['Located entry on page 2, row 1',
  'Previous page ends at '+first.at(-1),'> '+last[0]]);
 const result=spawnSync(process.argv[2],['--console'],{
  input:commands.join('\n')+'\n',encoding:'utf8',timeout:10000
 });
 assert.ifError(result.error);
 assert.equal(result.status,0,result.stderr);
 assert.deepEqual(result.stdout.split('\n'),[...expected,'']);
 console.log('PASS: IDF console and WebUI agree on 130 names, the catalog, 26 reports, 26 memory plans and the full UTF-8 page and cursor');
}

async function checkLongPage(catalog,reports,layouts){
 const protocol=0,data=new Uint8Array(catalog[protocol].size);
 const names=Array.from({length:9},(_,i)=>'Folder '+i+' '+'á'.repeat(24)+'x.rfid');
 for(const name of names){
  assert.equal(Buffer.byteLength(name),63);
  await run({operation:'save',name,protocol,data});
 }
 const first=await run({operation:'list'});
 assert.equal(link.responseSize,24+8*64);
 assert.equal(first.more,true);
 assert.deepEqual(first.files,names.slice(0,8));
 const last=await run({operation:'list',name:first.files.at(-1)});
 assert.equal(last.more,false);
 assert.deepEqual(last.files,names.slice(8));
 if(!volume){
  checkConsole(catalog,reports,layouts,first.files,last.files);
  console.log('PASS: RFID payloads, BLE MTUs 23/247/512, USB partial transfers, SPI failure, stalls and session retirement');
 }
 const extra=[...'9ABCDEF'].map(c=>names[8].replace('Folder 8','Folder '+c));
 for(const name of extra)await run({operation:'save',name,protocol,data});
 const ordered=[...(volume?['Box','Café']:[]),...names,...extra];
 const jump=await run({operation:'locate',name:ordered[15]});
 assert.equal(link.responseSize,602);
 assert.deepEqual(jump.location,{cursor:ordered[7],position:15});
 assert.deepEqual(jump.files,ordered.slice(8,16));
 assert.equal(jump.more,ordered.length>16);assert.equal(jump.record,null);
 for(const name of extra)await run({operation:'delete',name});
 const source=names.pop(),destination=source.replace('Folder 8','Folder 9');
 assert.equal(Buffer.byteLength(destination),63);
 await run({operation:'rename',name:source,destination});
 assert.equal(link.longestRequest,12+2*63);
 assert.deepEqual((await run({operation:'load',name:destination})).record,{protocol,data});
 assert.deepEqual((await run({operation:'list',name:first.files.at(-1)})).files,[destination]);
 for(const name of [...names,destination])await run({operation:'delete',name});
}

const favorite=(action='list',path={},page=0,ok=true)=>run({operation:'favorites',favorite:{action,page},...path},ok);
async function checkHistoricalFile(){
 const original={folder:'Café',name:'Old.RFID'};
 const moved={folder:'Box',name:'Historical.rfid'};
 const inspect=async path=>{
  const info=await run({operation:'fileInfo',...path});
  assert.match(info.report,/^RFID  Indala26\nLegacy I40134 converted\nSize  \d+ bytes\nModified\n/);
  assert.match(info.report,/\nVersion  1\nStored  4 bytes$/);
  assert.doesNotMatch(info.report,/00 00|Preserve this comment|Data:/);
  assert.equal(info.record,null);assert.equal(info.pulses,0);
  return info.report;
 };
 await session.loadCatalog({labels:true});
 const converted=await run({operation:'load',...original});
 assert.deepEqual(converted.record,{protocol:6,data:new Uint8Array([0,0,0,0])});
 await run({operation:'save',name:'Converted.rfid',protocol:6,data:new Uint8Array([0,0,0,0])});
 assert.deepEqual((await run({operation:'load',name:'Converted.rfid'})).record,
                 {protocol:6,data:new Uint8Array([0,0,0,0])});
 await run({operation:'edit',name:'Converted.rfid',protocol:6,data:new Uint8Array([1,0,0,0])});
 assert.deepEqual((await run({operation:'load',name:'Converted.rfid'})).record,
                 {protocol:6,data:new Uint8Array([1,0,0,0])});
 await run({operation:'delete',name:'Converted.rfid'});
 const initial=await inspect(original);
 assert.deepEqual((await favorite('pin',{...original,name:'OLD.rfid'})).paths,[original]);
 await run({operation:'move',...original,destination:moved.folder});
 assert.equal((await run({operation:'fileInfo',...original},false)).error,0x105);
 await run({operation:'rename',folder:moved.folder,name:original.name,destination:moved.name});
 assert.deepEqual((await favorite()).paths,[moved]);
 assert.deepEqual((await run({operation:'search',query:'Histori'})).paths,[moved]);
 assert.deepEqual((await run({operation:'locate',...moved})).files,[moved.name]);
 assert.equal(await inspect(moved),initial);
 assert.equal((await favorite('unpin',moved)).favorite.total,0);
 console.log('PASS: %s historical file metadata and favorites survive remount, move and rename',volume);
}

async function checkFavorites(first,protocol,data){
 const {folder}=first;
 const others=Array.from('CDEF',letter=>({folder,name:letter.repeat(58)+'.rfid'}));
 const expected=[first,...others];
 assert.deepEqual((await favorite('pin',first)).paths,[first]);
 for(const path of others){
  await run({operation:'save',...path,protocol,data});
  assert.equal((await favorite('pin',path)).favorite.position,expected.indexOf(path));
 }
 const page=await favorite();
 assert.equal(page.more,true);assert.deepEqual(page.favorite,{action:'list',total:5,position:0});
 assert.equal(page.record,null);assert.equal(page.pulses,0);assert.equal(page.report,'');
 assert.deepEqual(page.paths,expected.slice(0,4));
 const tail=await favorite('list',{},1);
 assert.equal(tail.more,false);assert.deepEqual(tail.paths,expected.slice(4));
 assert.equal((await favorite('pin',others[3])).favorite.total,5);
 assert.equal((await favorite('up',others[3])).favorite.position,3);
 assert.deepEqual((await favorite('list',{},1)).paths,[others[2]]);
 assert.equal((await favorite('down',others[3])).favorite.position,4);
 assert.equal((await favorite('up',first,0,false)).error,0x10d);
 assert.equal((await favorite('down',others[3],0,false)).error,0x10d);
 assert.equal((await favorite('list',{},2,false)).error,0x105);
 assert.equal((await favorite('unpin',others[3])).favorite.position,3);
 assert.equal((await favorite('unpin',others[3],0,false)).error,0x105);
 for(const path of others)await run({operation:'delete',...path});
 assert.deepEqual((await favorite()).paths,[first]);
 console.log('PASS: %s persistent favorites, 539-byte page, crossing page boundaries, unpin and delete',volume||'host');
}
async function checkFolders(){
 const leaf='Q'.repeat(59),folder='Box/'+leaf,name='A'.repeat(58)+'.rfid',destination='B'.repeat(58)+'.rfid';
 const protocol=0,data=new Uint8Array(5);
 if(!volume){
  mkdirSync('rfid/'+folder,{recursive:true});
  mkdirSync('rfid/Café');
 }
 await run({operation:'save',name,protocol,data});
 assert.deepEqual((await run({operation:'list'})).files,[name]);
 const page=await run({operation:'list',folder:''});
 assert.deepEqual(page.files,[name,'Box','Café']);assert.equal(page.folderMask,6);
 const tail=await run({operation:'list',folder:'',name:'Box'});
 assert.deepEqual(tail.files,['Café']);assert.equal(tail.folderMask,1);
 const match=await run({operation:'locate',name:'Café'});
 assert.deepEqual(match.files,page.files);assert.equal(match.folderMask,page.folderMask);
 assert.deepEqual(match.location,{position:2,cursor:''});
 assert.equal((await run({operation:'locate',name:'assets'},false)).error,0x105);
 const child=await run({operation:'list',folder:'Box'});
 assert.deepEqual(child.files,[leaf]);assert.equal(child.folderMask,1);
 await run({operation:'list',folder:'Box/Gone'},false);
 const rawName='Bench.psk.raw',rawPath='rfid/Café/'+rawName;
 const rawFile=Buffer.from('5249464c01000000002474470000803e000800000400000001040208','hex');
 if(!volume)writeFileSync(rawPath,rawFile,{flag:'wx'});
 const rawRoot=await run({operation:'rawList'});
 assert.deepEqual(rawRoot.files,['Box','Café']);assert.equal(rawRoot.folderMask,3);
 const rawPage=await run({operation:'rawList',folder:'Café'});
 const rawFolder=await run({operation:'rawLocate',name:'Café'});
 assert.deepEqual(rawFolder.files,rawRoot.files);assert.equal(rawFolder.folderMask,3);
 assert.deepEqual(rawFolder.location,{position:1,cursor:''});
 const locatedRaw=await run({operation:'rawLocate',folder:'Café',name:rawName});
 assert.deepEqual(locatedRaw.files,rawPage.files);assert.equal(locatedRaw.report,'');
 assert.deepEqual(locatedRaw.location,{position:0,cursor:''});
 assert.equal((await run({operation:'rawLocate',folder:'Café',name:rawName.toUpperCase()},false)).error,0x105);
 assert.equal((await run({operation:'rawLocate',name},false)).error,0x105);
 assert.equal((await run({operation:'locate',folder:'Café',name:rawName},false)).error,0x105);
 assert.deepEqual(rawPage.files,[rawName]);assert.equal(rawPage.folderMask,0);
 assert.deepEqual((await run({operation:'rawList',folder:'Café',name:rawName})).files,[]);
 const rawResult=await run({operation:'rawAnalyze',folder:'Café',name:rawName});
 assert.deepEqual(rawResult.rawProgress,{size:28,offset:28,issue:0,reason:''});
 const legacyStatus=await link.command(0x13,0x21,session.payload());
 assert.equal(legacyStatus[0],1);
 assert.equal(new TextDecoder().decode(legacyStatus.subarray(26)),rawResult.report);
 if(!volume){
  const limit=4*1024*1024,askPath='rfid/Café/Limit.ask.raw',pskPath='rfid/Café/Limit.psk.raw';
  const pair={operation:'rawPair',folder:'Café',name:'Limit.psk.raw'};
  const full=Buffer.alloc(limit,1);
  rawFile.copy(full,0,0,20);
  for(let offset=20;offset<limit;offset+=2052)full.writeUInt32LE(Math.min(2048,limit-offset-4),offset);
  writeFileSync(askPath,full,{flag:'wx'});writeFileSync(pskPath,full,{flag:'wx'});
  const maximum=await run(pair);
  assert.deepEqual(maximum.rawProgress,{part:2,size:limit,offset:limit,issue:0,reason:''});
  assert.equal(maximum.report.split('Blocks  2044\nPairs  2093054\nWarnings  0').length,3);
  assert.equal(maximum.report.split('High share  100.0%').length,3);
  assert.equal(maximum.record,null);assert.equal(maximum.pulses,0);
  assert.deepEqual(readFileSync(pskPath),full);
  writeFileSync(pskPath,full.subarray(0,-1));
  const cut=await run(pair,false);
  assert.equal(cut.error,0x108);assert.equal(cut.report,'');
  assert.deepEqual(cut.rawProgress,{part:2,size:limit-1,offset:limit-1,issue:10,reason:'Short block'});
  writeFileSync(pskPath,Buffer.alloc(limit+1));
  const over=await run(pair,false);
  assert.equal(over.error,0x104);assert.equal(over.report,'');
  assert.deepEqual(over.rawProgress,{part:2,size:0,offset:0,issue:0,reason:''});
  assert.deepEqual(readFileSync(askPath),full);
  assert.equal(readFileSync(pskPath).length,limit+1);
  unlinkSync(askPath);unlinkSync(pskPath);
  const invalidName='Broken.raw',invalidPath='rfid/Café/'+invalidName;
  for(const [index,value,offset,reason] of [
   [0,0,0,'Bad signature'],[4,2,4,'Unsupported RAW file version'],
   [11,127,8,'Invalid carrier'],[15,255,12,'Invalid duty'],[17,9,16,'Bad block limit'],
   [20,0,20,'Bad block length'],[20,6,28,'Short block'],[27,128,28,'Short counter'],
   [26,128,28,'Incomplete pair']]){
   const broken=Buffer.from(rawFile);
   broken[index]=value;
   writeFileSync(invalidPath,broken,{flag:'wx'});
   const invalid=await run({operation:'rawAnalyze',folder:'Café',name:invalidName},false);
   assert.equal(invalid.error,index===4?0x106:0x108);
   assert.equal(invalid.rawProgress.size,28);
   assert.equal(invalid.rawProgress.offset,offset);
   assert.equal(invalid.rawProgress.reason,reason);
   assert.equal(invalid.report,'');assert.equal(invalid.record,null);assert.equal(invalid.pulses,0);
   const old=await link.command(0x13,0x21,session.payload());
   assert.equal(old.length,26);assert.equal(old[0],1);assert.equal(old[1],9);
   assert.deepEqual(readFileSync(invalidPath),broken);
   unlinkSync(invalidPath);
  }
 }
 const rawInfo=await run({operation:'fileInfo',folder:'Café',name:rawName});
 const fileInfo=await run({operation:'fileInfo',name});
 const matches=await run({operation:'search',query:'psK.R'});
 assert.deepEqual(matches.paths,[{folder:'Café',name:rawName}]);
 assert.equal(matches.more,false);assert.equal(matches.pulses,0);assert.equal(matches.record,null);
 assert.deepEqual((await run({operation:'search',query:'psk',...matches.paths[0]})).paths,[]);
 assert.deepEqual((await run({operation:'search',query:'.RFID'})).paths,[{name,folder:''}]);
 for(const result of [rawInfo,fileInfo]){
  assert.equal(result.record,null);assert.equal(result.pulses,0);
  assert.doesNotMatch(result.report,/Data:|Pairs|Warnings|01 02|00 00/);
  assert.match(result.report,/\nModified\n(?:Unavailable|\d{4}-\d{2}-\d{2} \d\d:\d\d:\d\d)\n/);
 }
 assert.match(rawInfo.report,/^Header  RAW v1\nSize  28 bytes/);
 assert.match(rawInfo.report,/\nCarrier  62500 Hz\nDuty  25.0%\nBlock limit  2048 bytes\nBody  Not checked$/);
 assert.match(fileInfo.report,/^RFID  EM4100\nSize  \d+ bytes/);
 assert.match(fileInfo.report,/\nVersion  1\nStored  5 bytes$/);
 assert.equal((await run({operation:'fileInfo',name:'Gone.raw'},false)).error,0x105);
 assert.equal(rawResult.record,null);assert.equal(rawResult.pulses,0);
 assert.equal(rawResult.report,'Carrier  62500 Hz\nDuty  25.0%\nBlocks  1\nPairs  2\nWarnings  0\n'+
  'Valid high  3 us\nValid total  12 us\nHigh share  25.0%');
 const missingRaw=await run({operation:'rawAnalyze',name:'Gone.raw'},false);
 assert.equal(missingRaw.error,0x105);assert.equal(missingRaw.report,'');
 const sub='Box/Items';
 await run({operation:'createFolder',folder:sub});
 assert.equal((await run({operation:'createFolder',folder:sub},false)).error,0x10d);
 assert.equal((await run({operation:'createFolder',folder:'Gone/Items'},false)).error,0x105);
 const move=(name,folder,destination,ok=true)=>run({operation:'move',folder,name,destination},ok);
 assert.deepEqual((await favorite()).paths,[]);
 assert.equal((await favorite('pin',{name:'Gone.raw'},0,false)).error,0x105);
 await favorite('pin',{folder:'Café',name:rawName});
 await move(rawName,'Café',sub);
 assert.deepEqual((await favorite()).paths,[{folder:sub,name:rawName}]);
 assert.deepEqual((await run({operation:'rawList',folder:'Café'})).files,[]);
 assert.deepEqual((await run({operation:'rawList',folder:sub})).files,[rawName]);
 assert.equal((await run({operation:'rawAnalyze',folder:sub,name:rawName})).report,rawResult.report);
 await move(rawName,sub,'Café');
 assert.equal((await favorite('unpin',{folder:'Café',name:rawName})).favorite.total,0);
 if(!volume){
  const input='rfid folder Café raw_list\nrfid job\nrfid folder Café raw_analyze Bench.psk.raw\nrfid job\n'+
   'rfid folder Café raw_locate Bench.psk.raw\nrfid job\n'+
   'rfid folder Café file_info Bench.psk.raw\nrfid job\nrfid search psK.R\nrfid job\n'+
   'rfid mkdir Box/Extra\nrfid job\nrfid folder Café move Bench.psk.raw Box/Extra --confirm\nrfid job\n'+
   'rfid folder Box/Extra move Bench.psk.raw / --confirm\nrfid job\nrfid move Bench.psk.raw Café --confirm\nrfid job\n'+
   'rfid folder Café pin Bench.psk.raw\nrfid job\nrfid pin '+name+'\nrfid job\nrfid fav_up '+name+'\nrfid job\n'+
   'rfid fav_down '+name+'\nrfid job\nrfid favorites 1\nrfid job\nrfid unpin '+name+'\nrfid job\n'+
   'rfid folder Café unpin Bench.psk.raw\nrfid job\n'+
   'rfid folder Café raw_rename Bench.psk.raw "Test A.RAW" --confirm\nrfid job\n'+
   'rfid folder Café raw_rename "Test A.RAW" Bench.psk.raw --confirm\nrfid job\n'+
   'rfid raw_delete "Spare Sample.raw" --confirm\nrfid job\n';
  writeFileSync('rfid/Spare Sample.raw',rawFile,{flag:'wx'});
  const result=spawnSync(process.argv[2],['--console'],{input,encoding:'utf8',timeout:10000});
  assert.equal(result.status,0,result.stderr);
  assert.ok(result.stdout.includes('\nBench.psk.raw\n'),result.stdout);
  assert.ok(result.stdout.includes('Located entry on page 1, row 1\n> Bench.psk.raw\n'));
  assert.ok(result.stdout.includes('RAW file  Café/Bench.psk.raw\n'+rawResult.report+'\n'));
  assert.ok(result.stdout.includes('File  Café/Bench.psk.raw\n'+rawInfo.report+'\n'));
  assert.ok(result.stdout.includes('Search  psK.R\nCafé/Bench.psk.raw\n'));
  assert.ok(result.stdout.includes('New folder  Box/Extra\nFolder created.'));
  assert.ok(result.stdout.includes('Move  Café/Bench.psk.raw -> Box/Extra/Bench.psk.raw\nFile moved.'));
  assert.ok(result.stdout.includes('Move  Box/Extra/Bench.psk.raw -> Bench.psk.raw\nFile moved.'));
  assert.ok(result.stdout.includes('Move  Bench.psk.raw -> Café/Bench.psk.raw\nFile moved.'));
  rmdirSync('rfid/Box/Extra');
  assert.ok(result.stdout.includes('Favorites  2  Page 1\n> 1 '+name+'\n  2 Café/Bench.psk.raw\n'));
  assert.ok(result.stdout.includes('Favorites  0  Page 1\nNo favorites.'));
  assert.ok(result.stdout.includes('RAW rename  Café/Bench.psk.raw\nNew filename  Test A.RAW\nRAW file renamed.'));
  assert.ok(result.stdout.includes('RAW delete  Spare Sample.raw\nRAW file deleted.'));
  assert.deepEqual(readFileSync(rawPath),rawFile);
 }
 const renamedRaw='Review 1.RAW';
 await favorite('pin',{folder:'Café',name:rawName});
 const renamedPage=await run({operation:'rawRename',folder:'Café',name:rawName,destination:renamedRaw});
 assert.equal(renamedPage.record,null);assert.equal(renamedPage.report,'');assert.equal(renamedPage.pulses,0);
 assert.deepEqual((await favorite()).paths,[{folder:'Café',name:renamedRaw}]);
 assert.equal((await run({operation:'rawAnalyze',folder:'Café',name:renamedRaw})).report,rawResult.report);
 assert.equal((await run({operation:'rawDelete',folder:'Café',name:rawName},false)).error,0x105);
 assert.equal((await run({operation:'rawDelete',folder:'Café',name:renamedRaw})).stage,7);
 assert.deepEqual((await run({operation:'rawList',folder:'Café'})).files,[]);
 assert.deepEqual((await favorite()).paths,[]);
 console.log('PASS: %s RAW reports, rename and delete with favorites across remounts',volume||'host');
 await run({operation:'save',folder:'Café',name:'First.RfId',protocol,data});
 assert.deepEqual((await run({operation:'list',folder:'Café'})).files,['First.RfId']);
 assert.equal((await run({operation:'locate',folder:'Café',name:'First.RfId'})).location.position,0);
 assert.equal((await run({operation:'locate',folder:'Café',name:'first.rfid'},false)).error,0x105);
 assert.equal((await run({operation:'rename',folder:'Café',name:'First.RfId',destination:'First.RfId'})).record,null);
 await run({operation:'save',folder:sub,name:'First.RfId',protocol,data:data.map(()=>1)});
 assert.equal((await move('First.RfId','Café',sub,false)).error,0x10d);
 assert.deepEqual((await run({operation:'load',folder:sub,name:'First.RfId'})).record.data,data.map(()=>1));
 await run({operation:'delete',folder:sub,name:'First.RfId'});
 await move('First.RfId','Café',sub);
 assert.equal((await move('First.RfId','Café',sub,false)).error,0x105);
 await move('First.RfId',sub,'');
 assert.deepEqual((await run({operation:'load',name:'First.RfId'})).record,{protocol,data});
 await move('First.RfId','','Café');
 if(!volume)rmdirSync('rfid/'+sub);
 console.log('PASS: %s nested directory, no-clobber, opaque file moves and root return',volume||'host');
 await run({operation:'delete',folder:'Café',name:'First.RfId'});
 assert.equal((await run({operation:'rename',folder:'Café',name:'First.RfId',destination:'First.RfId'},false)).error,0x105);
 await run({operation:'save',folder,name,protocol,data});
 await checkFavorites({folder,name},protocol,data);
 const maximum=await run({operation:'search',query:name,name,folder:''});
 assert.deepEqual(maximum.paths,[{folder,name}]);
 assert.deepEqual((await run({operation:'search',query:name,folder,name})).paths,[]);
 assert.equal((await run({operation:'save',folder,name,protocol,data},false)).error,0x10d);
 const replacement=data.map(()=>1);
 await run({operation:'edit',folder,name,protocol,data:replacement});
 await run({operation:'rename',folder,name,destination});
 assert.deepEqual((await favorite()).paths,[{folder,name:destination}]);
 assert.equal(link.longestRequest,201);
 assert.deepEqual((await run({operation:'load',folder,name:destination})).record,{protocol,data:replacement});
 assert.deepEqual((await run({operation:'load',name})).record,{protocol,data});
 assert.deepEqual((await run({operation:'list',folder})).files,[destination]);
 assert.deepEqual((await run({operation:'locate',folder,name:destination})).files,[destination]);
 if(!volume){
  const input=['rfid browse','rfid job','rfid folder Box browse','rfid job',
   'rfid folder '+folder+' locate '+destination,'rfid job',
   'rfid folder '+folder+' load '+destination,'rfid job'].join('\n')+'\n';
  const result=spawnSync(process.argv[2],['--console'],{input,encoding:'utf8',timeout:10000});
  assert.ifError(result.error);assert.equal(result.status,0,result.stderr);
  assert.ok(result.stdout.includes('[folder] Box\n[folder] Café\n'));
  assert.ok(result.stdout.includes('[folder] '+leaf+'\n'));
  assert.ok(result.stdout.includes('0101010101'),result.stdout);
  assert.ok(result.stdout.includes('Located entry on page 1, row 1\n> '+destination+'\n'));
  assert.ok(result.stdout.includes('File  ./rfid/'+folder+'/'+destination+'\nFormat summary: '));
 }
 await run({operation:'delete',folder,name:destination});
 assert.deepEqual((await favorite()).paths,[]);
 if(!volume)unlinkSync('rfid/.favorites');
 await run({operation:'delete',name});
 assert.deepEqual((await run({operation:'list',folder})).files,[]);
 if(!volume){
  const file='Old.rfid',path='rfid/'+folder+'/'+file;
  for(const [version,key,error,value,label,code,line] of [
   ['1','I40134',0x108,'00 00','Legacy I40134\nInvalid length',6,4],
   ['1','I40134',0x108,'00 00 00 00','Legacy I40134\nInvalid length',6,4],
   ['1','I40134',0x108,'00 '.repeat(33),'Legacy I40134\nInvalid length',6,4],
   ['1','I40134',0x108,'00 '.repeat(33)+'ZZ','Malformed',4,4],
   ['2','EM4100',0x106,'00 00','Unsupported version',2,2],
   ['1','Unlisted',0x106,'00 00','Unknown protocol',3,3],
   ['1','EM4100',0x108,'00 00','Malformed',5,4],
   ['1','EM4100',0x108,'00\n# text\0more','Malformed',7,5]]){
   const text='Filetype: Flipper RFID key\nVersion: '+version+'\nKey type: '+key+'\nData: '+value+'\n';
   writeFileSync(path,text,{flag:'wx'});
   for(const request of [{operation:'load'},{operation:'edit',protocol,data}]){
    const failed=await run({...request,name:file,folder},false);
    assert.equal(failed.error,error);
    assert.ok(!failed.record);
    assert.equal(failed.fileProblem.code,code);assert.equal(failed.fileProblem.line,line);
    assert.equal(failed.pulses,0);assert.equal(failed.report,'');assert.equal(failed.brief,'');
    const v1=await link.command(0x13,0x21,session.payload());
    assert.equal(v1.length,24);assert.equal(v1[0],1);
    if(request.operation==='load'){
     const v7=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),7));
     assert.equal(v7.length,25);assert.equal(v7[0],7);assert.equal(v7[24],0);
    }
    const info=await run({operation:'fileInfo',name:file,folder});
    assert.ok(info.report.startsWith('RFID  '+label+'\nSize  '));
    if(code===7)assert.match(info.report,/\nIssue  Embedded NUL\nLine  5$/);
    else if(code===3)assert.match(info.report,/\nLine  3$/);
    else if(version!=='1')assert.match(info.report,/\nLine  2$/);
    else if(value.includes('ZZ'))assert.match(info.report,/\nIssue  Invalid hex\nLine  4$/);
    else if(error===0x108)assert.ok(info.report.endsWith(
      '\nIssue  Wrong length\nLine  4\nStored  '+value.trim().split(' ').length+' bytes\nExpected  '+
      (key==='I40134'?3:5)+' bytes'));
    else assert.match(info.report,/\nVersion  1\nStored  3 bytes$/);
    assert.ok(!info.record&&!info.pulses&&!info.report.includes(value));
    assert.equal(readFileSync(path,'utf8'),text);
   }
   unlinkSync(path);
  }
  rmdirSync('rfid/'+folder);rmdirSync('rfid/Box');rmdirSync('rfid/Café');
 }
 console.log('PASS: %s RFID folders, UTF-8 cursor, 201-byte scoped rename and independent root records',volume||'host');
}

function nameCases(label){
 const stem=label.slice(0,11).replace(/[ /]/g,'_');
 return [['',stem+'_A5B607D8.rfid'],['date',stem+'_2026-12-21_23,30,00.rfid'],
  ['date-first','2026-12-21_23,30,00_'+stem+'.rfid'],['words',stem+'_round-wave.rfid'],
  ['words-first','Round-wave_'+stem+'.rfid']];
}
async function checkLibrary(){
 const empty=await run({operation:'list'});
 assert.deepEqual(empty.files,[]);
 assert.equal(empty.more,false);
 const catalog=await session.loadCatalog();
 assert.equal(formats.length,26);
 assert.deepEqual(catalog,formats.map(([name,size,mode],id)=>({
  id,name,size,ask:mode.includes('ASK'),psk:mode.includes('PSK')
 })));
 const labelled=await session.loadCatalog({labels:true});
 assert.deepEqual(labelled,catalog.map(entry=>({...entry,label:expectedLabel(entry)})));
 const names=[],reports=[],layouts=[],briefs=[];
 for(const entry of catalog){
  const {id:protocol,name:label,size}=entry;
  for(const [style,[,expected]] of nameCases(label).entries()){
   assert.equal(await session.suggestName(protocol,style),expected);
  }
  const data=reportInput(entry);
  const name=String(100-protocol)+'.rfid';
  names.push(name);
  const {report}=await run({operation:'info',protocol,data});
  reports.push(report);
  if(label==='FDX-B')assert.ok(report.includes('\nCountry  531  CW/CUW Curaçao\n'));
  const [,,mode,confirmations,family,bits]=formats[protocol];
  assert.deepEqual(report.split('\n').slice(0,6),[
   'Protocol  '+label,'Family  '+family,'Receiver  '+mode,'Stored  '+(size*8)+' bits',
   'Frame  '+bits+' bits','Confirmations  '+confirmations
  ]);
  assert.ok(report.split('\n').length<=20);
  const {report:layout}=await run({operation:'layout',protocol});
  layouts.push(layout);
  const lastBlock=bits/32;
  if(label==='Radio Key'){
   assert.match(layout,/RKKTH  Blocks 1-2\nRKKT  Blocks 1-3/);
   assert.match(layout,/RKKTH  Words 5-6\nRKKT  Words 5-7/);
  }else assert.deepEqual(layout.split('\n').slice(0,6),[
   'Plan  '+label,'No tag accessed','T5577  Page 0','Config  Block 0',
   'Data  Blocks 1-'+lastBlock,'Used  '+bits+' of 224 bits'
  ]);
  assert.equal(layout.includes('Password slot  Conflict'),lastBlock===7);
  assert.equal(layout.includes('EM4305  Plan'),[0,1,2,3,11,15,16,20,22,23].includes(protocol));
  assert.ok(layout.split('\n').length<=20&&!layout.includes('ID  '));
  await run({operation:'save',protocol,data,name});
  const loaded=await run({operation:'load',name});
  assert.deepEqual(loaded.record,{protocol,data});
  assert.equal(loaded.activity,null);
  const oldBrief=label==='FDX-B'?'531 CW/CUW  23.44 C / 74.20 F':report.split('\n')[label==='FDX-A'?7:6];
  assert.equal(loaded.brief,label==='FDX-B'?'531-000000000000 CW/CUW 23.44C/74.20F':
               label==='FDX-A'?'ID 0001020408  Odd parity OK':oldBrief);
  briefs.push(loaded.brief);
  assert.equal(loaded.fileProblem,undefined);assert.equal(link.responseSize,28+size+loaded.brief.length);
  const v7=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),7));
  assert.equal(v7[0],7);assert.equal(v7[24+size],loaded.brief.length);
  assert.equal(new TextDecoder().decode(v7.slice(25+size)),loaded.brief);
  const v5=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),5));
  assert.equal(v5[0],5);assert.equal(v5[24+size],loaded.brief.length);
  assert.equal(new TextDecoder().decode(v5.slice(25+size)),loaded.brief);
  const v3=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),3));
  assert.equal(v3[0],3);assert.equal(v3[24+size],oldBrief.length);
  assert.equal(new TextDecoder().decode(v3.slice(25+size)),oldBrief);
  const legacy=await link.command(0x13,0x21,session.payload());
  assert.equal(legacy[0],1);assert.equal(legacy.length,24+size);
 }
 if(!volume){
  const input='rfid rename '+names[0]+' '+names[0]+'\nrfid job\n'+names.map(name=>'rfid load '+name+'\nrfid job\n').join('');
  const terminal=spawnSync(process.argv[2],['--console'],{input,encoding:'utf8',timeout:10000});
  assert.ifError(terminal.error);
  assert.equal(terminal.status,0,terminal.stderr);
  assert.equal(terminal.stdout.split('\n').filter(s=>s==='Filename unchanged. Existing file verified.').length,1);
  assert.deepEqual(terminal.stdout.split('\n').filter(line=>line.startsWith('Format summary: ')),
                   briefs.map(brief=>'Format summary: '+brief));
  assert.deepEqual(terminal.stdout.split('\n').filter(line=>line.startsWith('File  ')),
                   names.map(name=>'File  ./rfid/'+name));
  for(const [i,report] of reports.entries()){
   const fields=report.split('\nCalculated layout')[0];
   assert.ok(terminal.stdout.includes('Format summary: '+briefs[i]+'\n'+fields+'\n'));
  }
  assert.ok(!terminal.stdout.includes('Calculated layout'));
  console.log('PASS: 26 file paths and summaries from UART match v9 and v7 Load and all stored fields from Info, v5/v3 preserve earlier summaries');
 }
 const protocol=0,data=new Uint8Array(catalog[0].size),name=names[0];
 assert.equal((await run({operation:'save',protocol,data:data.map(()=>1),name},false)).error,0x10d);
 assert.equal((await run({operation:'rename',name,destination:names[1]},false)).error,0x10d);
 assert.deepEqual((await run({operation:'load',name})).record,{protocol,data});
 assert.equal((await run({operation:'load',name:names[1]})).record.protocol,1);
 const mismatch=await run({operation:'edit',name,protocol:1,data:new Uint8Array(catalog[1].size)},false);
 assert.equal(mismatch.error,0x102);assert.equal(mismatch.record,null);
 assert.deepEqual(mismatch.fileProblem,{code:8,line:3,reason:'Protocol mismatch'});
 assert.deepEqual((await run({operation:'load',name})).record,{protocol,data});
 data.fill(1);
 await run({operation:'edit',name,protocol,data});
 const destination='á'.repeat(29)+'.rfid';
 await run({operation:'rename',name,destination});
 assert.equal((await run({operation:'load',name},false)).record,null);
 assert.deepEqual((await run({operation:'load',name:destination})).record,{protocol,data});
 names[0]=destination;
 if(volume){
  data.fill(2);
  await run({operation:'edit',name:destination,protocol,data});
  assert.deepEqual((await run({operation:'load',name:destination})).record,{protocol,data});
  const alternate='Café.rfid';
  await run({operation:'save',name:alternate,protocol,data});
  assert.equal((await run({operation:'save',name:'CAFÉ.rfid',protocol,data:new Uint8Array(data.length)},false)).error,0x10d);
  assert.equal((await run({operation:'rename',name:destination,destination:'café.rfid'},false)).error,0x10d);
  assert.deepEqual((await run({operation:'load',name:'CAFÉ.rfid'})).record,{protocol,data});
  const firstPin=await favorite('pin',{name:'CAFÉ.RFID'});
  const pinned=firstPin.paths[0];
  assert.equal(pinned.name,alternate,'A new favorite must use the on-card basename for exact Locate');
  const pinnedPage=await run({operation:'locate',...pinned});
  assert.equal(pinnedPage.files[pinnedPage.location.position%8],alternate);
  assert.deepEqual((await favorite('pin',{name:alternate})).paths,[{folder:'',name:alternate}]);
  const duplicate=await favorite('pin',{name:'CAFÉ.rfid'});
  assert.equal(duplicate.favorite.total,1,'FAT case aliases must share one favorite');
  assert.deepEqual(duplicate.paths,[{folder:'',name:alternate}]);
  await run({operation:'rename',name:'CAFÉ.rfid',destination:'Renamed.rfid'});
  assert.deepEqual((await favorite()).paths,[{folder:'',name:'Renamed.rfid'}]);
  await run({operation:'delete',name:'Renamed.rfid'});
  assert.equal((await favorite()).favorite.total,0);
  const mixed='ÄÅÆÇÉÑÖÜΣΦ.rfid',lower='äåæçéñöüσφ.rfid';
  await run({operation:'save',name:mixed,protocol,data});
  assert.equal((await favorite('pin',{name:mixed})).favorite.total,1);
  assert.equal((await favorite('pin',{name:lower})).favorite.total,1);
  await run({operation:'delete',name:lower});
  assert.equal((await favorite()).favorite.total,0);
  console.log('PASS: %s favorite aliases, rename and delete across CP437 case pairs',volume);
 }
 const listed=[];
 let more=true;
 while(more){
  const page=await run({operation:'list',name:listed.at(-1)});
  assert.ok(page.files.length>0&&page.files.length<=8);
  listed.push(...page.files);
  assert.ok(listed.length<=names.length);
  more=page.more;
 }
 assert.deepEqual(listed,names.sort((a,b)=>Buffer.compare(Buffer.from(a),Buffer.from(b))));
 const scoped=volume?[...listed,'Box','Café'].sort((a,b)=>Buffer.compare(Buffer.from(a),Buffer.from(b))):listed;
 for(const [position,file] of scoped.entries()){
  const page=await run({operation:'locate',name:file});
  const start=position-position%8;
  assert.deepEqual(page.location,{position,cursor:scoped[start-1]??''});
  assert.deepEqual(page.files,scoped.slice(start,start+8));
  assert.equal(page.more,start+8<scoped.length);
  assert.equal(page.folderMask,volume&&start===24?6:0);assert.equal(page.record,null);
 }
 for(const file of listed)await run({operation:'delete',name:file});
 const pet=catalog.find(e=>e.name==='FDX-B');
 for(const animal of [0,1]){
  const bytes=reportInput(pet);bytes[6]=0;bytes[7]=animal;
  const sample='Temperature.rfid';
  const description='531-000000000000 CW/CUW 23.44C/74.20F?';
  const details='Extra data  No\nTemp code  23.44 C / 74.20 F';
  const {report}=await run({operation:'info',protocol:pet.id,data:bytes});
  assert.ok(report.includes('ID  531-000000000000\nAnimal  '+(animal?'Yes':'No')+'\n'+details));
  await run({operation:'save',protocol:pet.id,data:bytes,name:sample});
  const unmarked=await run({operation:'load',name:sample});
  assert.equal(unmarked.brief,description);
  assert.deepEqual(unmarked.record.data,bytes);
  const v5=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),5));
  assert.equal(v5[0],5);
  assert.equal(new TextDecoder().decode(v5.slice(25+bytes.length)),
               animal?description:'531 CW/CUW  23.44 C / 74.20 F?');
  const old=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),3));
  assert.equal(old[0],3);
  assert.equal(new TextDecoder().decode(old.slice(25+bytes.length)),'531 CW/CUW  Unavailable');
  if(!volume){
   const terminal=spawnSync(process.argv[2],['--console'],{
    input:'rfid load '+sample+'\nrfid job\n',encoding:'utf8',timeout:10000
   });
   assert.ifError(terminal.error);
   assert.equal(terminal.status,0,terminal.stderr);
   assert.ok(terminal.stdout.includes('Format summary: '+description+'\n'));
   assert.ok(terminal.stdout.includes('Animal  '+(animal?'Yes':'No')+'\n'+details));
  }
  await run({operation:'delete',name:sample});
 }
 await checkLongPage(catalog,reports,layouts);
 await checkFolders();
 assert.deepEqual((await run({operation:'list'})).files,[]);
 console.log('PASS: WebUI → Host Link → P4 → %s, 26 reports, briefs, plans and files, four pages, exact focus, 536/602-byte responses, edit, 138-byte rename, delete and conflicts',volume||'host');
}

async function checkDiagnostics(){
 await session.loadCatalog();
 const query={operation:'config',target:1,timeout:0};
 const publicSettings=await run(query);
 assert.equal(publicSettings.record,null);
 assert.equal(publicSettings.submitted,false);
 assert.ok(publicSettings.pulses>0);
 assert.deepEqual(publicSettings.report.split('\n'),[
  'EM4305  Word 4','Reply parity  OK','Coding  Biphase','Rate  RF/32','Delay code  0',
  'Last word  8','Reader first  No','Pigeon mode  No','Write login  Required',
  'Word locks  Unknown','No writes issued'
 ]);
 for(const code of [0x108,0x107]){
  const failure=await run(query,false);
  assert.equal(failure.error,code);assert.equal(failure.report,'');assert.equal(failure.record,null);
  assert.equal(failure.submitted,false);
 }
 const expected=['Window  2000 ms','Pulses  4','High  2','Low  2','Min  127 us','Mean  319 us','Max  512 us',
  'Observed  1278 us','High time  49.9%','High mean  319 us','Low mean  320 us','Width distribution',
  '<128 us  1','128-511 us  2','>=512 us  1'];
 for(const [protocol,mode] of [[253,'ASK'],[254,'PSK']]){
  const name=mode+'.txt';
  const signal=await run({operation:'signal',protocol,timeout:2000,name});
  assert.deepEqual(signal.report.split('\n'),['Signal  '+mode,...expected]);
  assert.equal(signal.record,null);
  assert.equal(readFileSync('rfid/'+name,'utf8').trimEnd(),signal.report);
  unlinkSync('rfid/'+name);
 }
 await session.loadCatalog({labels:true});
 for(const [protocol,lastMode] of [[253,1],[254,2]]){
  const read=await run({operation:'read',protocol,timeout:50},false);
  assert.equal(read.error,0x107);
  assert.equal(read.record,null);assert.equal(read.readFlags,0);
  assert.equal(read.pulses,256);
  assert.deepEqual(read.activity,{askStarts:Number(lastMode===1),pskStarts:Number(lastMode===2),
                                  signalStarts:1,candidateStarts:0,lastMode});
  assert.equal(read.brief,'');assert.equal(link.responseSize,40);
  assert.deepEqual(read.history,{count:3,events:[lastMode,3,4]});
  const v5=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),5));
  assert.equal(v5[0],5);assert.equal(v5.length,40);
  assert.deepEqual([...v5.slice(-3)],read.history.events);
  const v4=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),4));
  assert.equal(v4[0],4);assert.equal(v4.length,40);
  assert.deepEqual([...v4.slice(-3)],read.history.events);
  const v3=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),3));
  assert.equal(v3[0],3);assert.equal(v3.length,33);
  const v2=await link.command(0x13,0x21,Uint8Array.of(...session.payload(),2));
  assert.equal(v2[0],2);assert.equal(v2.length,32);
  const legacy=await link.command(0x13,0x21,session.payload());
  assert.equal(legacy.length,24);assert.equal(legacy[0],1);
  assert.deepEqual((await session.status()).activity,read.activity);
 }
 console.log('PASS: transient field indication survives a timeout through RMT, read service, v1/v2/v3/v4/v5/v7 polling, ordered events and BLE/USB frame fixtures');
 const passive=await run({operation:'detect',timeout:200});
 assert.deepEqual(passive.field,{hz:0,duty:0,measured:180010,edges:3,windows:2,present:true});
 assert.equal(passive.pulses,0);assert.equal(passive.record,null);
 assert.deepEqual(passive.report.split('\n'),['External field','Samples  2','In band  2','Last window  100 ms',
   'Field  Present','Measured  180010 Hz','Data edges  3','Passive only']);
 const fast=await run({operation:'detect',timeout:100});
 assert.deepEqual(fast.field,{hz:0,duty:0,measured:425000,edges:3,windows:1,present:false});
 assert.ok(fast.report.includes('In band  0')&&fast.report.includes('Field  Absent'));
 const current=session.ticket;
 const previews=[];
 for(const [request,expected,frequency,percent] of [
  [{hz:123400,duty:456},[123400,456,648,117,123457,457],'123456.7901','45.7031'],
  [{divider:648,high:117},[123457,457,648,117,123457,457],'123456.7901','45.7031'],
  [{divider:571,high:230},[140000,898,571,230,140105,898],'140105.0788','89.8438'],
  [{hz:62500,duty:100},[62500,100,1280,26,62500,102],'62500.0000','10.1562']
 ]){
  const result=await session.previewTimer(request);
  const {hz,duty,divider,high,timerHz,timerDuty}=result;
  const model=formatRfidTimer(result);
  assert.deepEqual(model,{hz:frequency,dutyPercent:percent});
  assert.deepEqual([hz,duty,divider,high,timerHz,timerDuty],expected);
  assert.equal(session.ticket,current);
  previews.push('LEDC preview target_hz='+hz+' duty_permille='+duty+' divider_q8='+divider+
    ' high_ticks='+high+' estimated_hz='+timerHz+' estimated_duty_permille='+timerDuty);
  previews.push('LEDC model frequency_hz='+model.hz+' duty_percent='+model.dutyPercent);
 }
 assert.deepEqual((await session.status()).field,fast.field);
 const active=await run({operation:'tune',timeout:300,hz:123400,duty:456});
 assert.deepEqual(active.field,{hz:123400,duty:456,measured:123390,edges:7,windows:3,present:true,
                                  timerHz:123457,timerDuty:457});
 assert.equal(active.pulses,0);assert.equal(active.record,null);
 assert.deepEqual(active.report.split('\n'),['Carrier tuning','Samples  3','In band  3','Last window  100 ms',
   'Field  Present','Measured  123390 Hz','Data edges  7','Target  123400 Hz','Timer  123457 Hz',
   'Duty set  45.6%','Timer duty  45.7%','Carrier stopped']);
 const legacyTune=await link.command(0x13,0x21,session.payload());
 assert.equal(legacyTune[0],1);assert.equal(new TextDecoder().decode(legacyTune.slice(46)),active.report);
 const result=spawnSync(process.argv[2],['--diagnostics','--console'],{
  input:'rfid config em4305\nrfid job\nrfid signal psk\nrfid job\nrfid detect 200\nrfid job\n'+
   'rfid timer 123400 456\nrfid timer ticks 648 117\nrfid timer ticks 571 230\nrfid timer 62500 100\n'+
   'rfid tune 123400 456 300\nrfid job\n',encoding:'utf8',timeout:10000
 });
 assert.equal(result.status,0,result.stderr);
 assert.deepEqual(result.stdout.trimEnd().split('\n'),[
  'RFID ticket 1 accepted; use rfid job.',
  'ticket=1 operation=12 stage=7 active=0 error=ESP_OK cleanup=ESP_OK pulses='+publicSettings.pulses+' write_submitted=0',
  ...publicSettings.report.split('\n'),
  'RFID ticket 2 accepted; use rfid job.',
  'ticket=2 operation=10 stage=7 active=0 error=ESP_OK cleanup=ESP_OK pulses=4 write_submitted=0',
  'Signal  PSK',...expected,
  'RFID ticket 3 accepted; use rfid job.',
  'ticket=3 operation=13 stage=7 active=0 error=ESP_OK cleanup=ESP_OK pulses=0 write_submitted=0',
  ...passive.report.split('\n'),...previews,
  'RFID ticket 4 accepted; use rfid job.',
  'ticket=4 operation=14 stage=7 active=0 error=ESP_OK cleanup=ESP_OK pulses=0 write_submitted=0',
  ...active.report.split('\n')
 ]);
 console.log('PASS: EM4305 config, parity, deadline, ASK/PSK aggregates via RMT callbacks and passive / tune counter fixtures via worker, terminal, Host Link and WebUI');
}

async function checkOutputs(){
 await session.loadCatalog({labels:true});
 const detect={operation:'detect',timeout:100},tune={operation:'tune',timeout:100,hz:125000,duty:500};
 for(const request of [detect,tune,detect,tune]){
  const failure=await run(request,false);
  assert.equal(failure.error,0x10d);assert.equal(failure.cleanupError,0);
  assert.equal(failure.field.windows,0);assert.equal(failure.field.measured,0);
  assert.equal(failure.field.present,false);assert.equal(failure.report,'');
  assert.equal(failure.submitted,false);assert.equal(failure.record,null);
  assert.equal(link.responseSize,request===detect?46:52);
  const legacy=await link.command(0x13,0x21,session.payload());
  assert.equal(legacy.length,46);assert.equal(legacy[1],9);
  assert.equal(new DataView(legacy.buffer).getInt32(8,true),0x10d);
  assert.ok(legacy.slice(20).every(byte=>!byte));
 }
 for(const request of [detect,tune]){
  const clean=await run(request);
  assert.equal(clean.field.windows,1);assert.equal(clean.field.present,true);
  assert.ok(clean.report.includes('Samples  1'));
 }
 const result=spawnSync(process.argv[2],['--outputs','--console'],{
  input:'rfid detect 100\nrfid job\nrfid tune 125000 500 100\nrfid job\n'.repeat(3),
  encoding:'utf8',timeout:10000
 });
 assert.equal(result.status,0,result.stderr);
 assert.equal(result.stdout.match(/stage=9 active=0 error=fixture cleanup=ESP_OK/g)?.length,4);
 assert.equal(result.stdout.match(/LF output high\. Check GPIO2 and GPIO11 before retrying\./g)?.length,4);
 assert.equal(result.stdout.match(/stage=7 active=0 error=ESP_OK cleanup=ESP_OK/g)?.length,2);
 assert.equal(result.stdout.match(/Samples  1/g)?.length,2);
 console.log('PASS: GPIO2/11 high blocks drive and counting through P4 worker, UART, BLE/USB frame fixtures and WebUI, then recovers');
}

async function checkShutdown(){
 await session.loadCatalog({labels:true});
 const request={operation:'detect',timeout:2000};
 await session.start(request);
 const active=await session.status();
 assert.equal(active.stage,2);
 assert.equal(active.field.windows,1);
 const cancelled=await session.status();
 assert.equal(cancelled.active,false);assert.equal(cancelled.stage,8);
 assert.equal(cancelled.report,'');assert.deepEqual(cancelled.field,active.field);
 assert.equal(session.attempted,false);
 await assert.rejects(session.start(request),/busy/i);
 assert.equal(session.ticket,0);assert.equal(session.attempted,false);
 console.log('PASS: final power-off cancels a Host Link detection, preserves the last sample and refuses reentry');
}

async function checkRawCancellation(){
 await session.loadCatalog({labels:true});
 let previous=0;
 const analyze={operation:'rawAnalyze',name:'Bench.raw'};
 const pair={operation:'rawPair',name:'Bench.ask.raw'};
 for(const request of [{operation:'rawList'},{operation:'rawLocate',name:analyze.name},analyze,pair]){
  await session.start(request);
  assert.ok(session.ticket&&session.ticket!==previous);previous=session.ticket;
  const pending=await session.status();
  assert.equal(pending.active,true);assert.equal(pending.stage,1);
  assert.equal(pending.pulses,0);assert.equal(pending.report,'');assert.deepEqual(pending.files,[]);
  if(request===analyze||request===pair){
   assert.equal(pending.rawProgress.part,request===pair?2:undefined);
   assert.equal(pending.rawProgress.size,1220);
   assert.ok(pending.rawProgress.offset>=24&&pending.rawProgress.offset<1220);
   assert.equal(pending.rawProgress.issue,0);
  }else assert.equal(pending.rawProgress,undefined);
  let waits=0;
  assert.ok(await session.stop({wait:async()=>{waits++;}}));assert.equal(waits,1);
  const cancelled=await session.status();
  assert.equal(cancelled.active,false);assert.equal(cancelled.stage,8);
  assert.equal(cancelled.record,null);assert.equal(cancelled.report,'');assert.deepEqual(cancelled.files,[]);
  if(request===analyze)assert.deepEqual(cancelled.rawProgress,{size:0,offset:0,issue:0,reason:''});
  if(request===pair)assert.deepEqual(cancelled.rawProgress,{size:0,offset:0,issue:0,reason:'',part:0});
 }
 // Closing the pipe disconnects the host during another in-flight storage operation.
 await session.start(pair);assert.ok(session.ticket!==previous);
 const active=await session.status();
 assert.equal(active.active,true);assert.equal(active.rawProgress.part,2);
}

async function checkLiveTuning(){
 await session.loadCatalog({labels:true});
 const request={operation:'tune',hz:125000,duty:500,timeout:2000};
 await session.start(request);
 const initial=await session.status();
 assert.equal(initial.stage,2);assert.equal(initial.report,'');
 assert.equal(initial.adjustmentWindow,0);
 assert.deepEqual(initial.field,{hz:125000,duty:500,measured:124990,edges:7,windows:1,present:true,
                                   timerHz:125000,timerDuty:500});
 const prediction=await session.previewTimer({hz:123400,duty:456});
 assert.equal(session.canAdjust,true);
 assert.deepEqual((await session.status()).field,initial.field);
 await session.adjust({hz:prediction.hz,duty:prediction.duty});
 const pending=await session.status();
 assert.equal(pending.adjustmentWindow,3);assert.deepEqual(pending.field,initial.field);
 const previous=await session.status();
 assert.equal(previous.adjustmentWindow,3);
 assert.deepEqual(previous.field,{...initial.field,windows:2});
 const changed=await session.status();
 assert.equal(changed.adjustmentWindow,3);
 assert.deepEqual(changed.field,{hz:123400,duty:456,measured:123390,edges:7,windows:3,present:true,
                                  timerHz:123457,timerDuty:457});
 assert.equal(changed.report,'');
 assert.equal(changed.field.timerHz,prediction.timerHz);
 assert.equal(changed.field.timerDuty,prediction.timerDuty);
 let waits=0;
 assert.ok(await session.stop({wait:async()=>{waits++;}}));assert.equal(waits,1);
 const cancelled=await session.status();
 assert.equal(cancelled.stage,8);assert.equal(cancelled.report,'');assert.deepEqual(cancelled.field,changed.field);
 assert.equal(cancelled.adjustmentWindow,3);
 await session.start(request);assert.equal((await session.status()).field.windows,1);
 // EOF triggers the host disconnect while the second worker is inside the counter.
 console.log('PASS: live WebUI adjustment through P4 worker, simulated LEDC/PCNT, transport frames, pending stop, cancellation and reentry');
}

try{
 if(volume==='--raw-live'){
  await checkRawCancellation();
 }else if(volume==='--shutdown'){
  await checkShutdown();
 }else if(volume==='--live'){
  await checkLiveTuning();
 }else if(volume==='--outputs'){
  await checkOutputs();
 }else if(volume==='--diagnostics'){
  await checkDiagnostics();
 }else if(scenario==='empty'){
  assert.deepEqual((await run({operation:'list'})).files,[]);
  for(let i=0;i<2;i++){
   const prepared=await run({operation:'prepare'});
   assert.equal(prepared.operation,15);
   assert.equal(link.responseSize,24);
   assert.deepEqual((await run({operation:'list',folder:''})).files,[]);
  }
  console.log('PASS: %s creates the fixed library root once and retains it after remount',volume);
 }else if(scenario==='conflict'){
  assert.equal((await run({operation:'prepare'},false)).error,0x103);
  const failure=await run({operation:'list'},false);
  assert.equal(failure.error,0x103); // ESP_ERR_INVALID_STATE
  await session.loadCatalog();
  assert.equal((await run({operation:'save',name:'X.rfid',protocol:0,data:new Uint8Array(5)},false)).error,0x103);
  assert.equal((await run({operation:'rename',name:'X.rfid',destination:'Y.rfid'},false)).error,0x103);
  assert.deepEqual(failure.files,[]);
  assert.equal(failure.more,false);
  console.log('PASS: %s reports a blocked RFID directory as a failed job',volume);
 }else if(scenario==='archive-pages'){
  assert.equal(session.catalog.length,0);
  const exact=await listPageInfo(link,'/sdcard/lfrfid/Wide');
  assert.deepEqual(exact,{entries:[{name:'─'.repeat(85),size:0,directory:false}],hasMore:false});
  assert.equal(link.responseSize,264);
  await assert.rejects(listPageInfo(link,'/sdcard/lfrfid/Over'),{deviceStatus:3});
  const sample={name:'Sample.ask.RAW',folder:''},record={name:'Histórico.RFID',folder:'Café'};
  const expected=Array.from({length:103},(_,i)=>({name:'Card'+String(i).padStart(3,'0')+'.rfid',folder:''}));
  expected.push(sample,record);
  const browse={operation:'search',archive:true,query:'.'};
  let cursor={};
  const received=[];
  for(let start=0;start<expected.length;start+=4){
   const page=await run({...browse,...cursor});
   assert.deepEqual(page.paths,expected.slice(start,start+4));
   assert.equal(page.more,start+4<expected.length);
   received.push(...page.paths);
   cursor=page.paths.at(-1);
  }
  assert.deepEqual(received,expected);
  assert.deepEqual((await run({...browse,...cursor})).paths,[]);
  assert.deepEqual((await run({...browse,query:'card10'})).paths,expected.slice(100,103));
  assert.deepEqual((await run({...browse,query:'histó'})).paths,[record]);
  assert.deepEqual((await run({...browse,archive:false})).paths,[sample,record]);
  for(const path of [sample,record]){
   const info={operation:'fileInfo',...path};
   const library=await run(info);
   assert.match(library.report,/  Empty\nSize  0 bytes/);
   const archived=await run({...info,archive:true});
   assert.match(archived.report,path===sample?/^Header  RAW v1/:/^RFID  Indala26\nLegacy I40134 converted/);
   assert.doesNotMatch(archived.report,/Preserve|00 00|Data:/);
   assert.equal((await run(info)).report,library.report);
  }
  assert.match((await run({operation:'rawAnalyze',archive:true,...sample})).report,/Pairs  2/);
  assert.equal((await run({operation:'rawAnalyze',...sample},false)).error,0x104);
  const missing=await run({operation:'rawPair',archive:true,...sample},false);
  assert.equal(missing.error,0x105);assert.equal(missing.report,'');
  assert.deepEqual(missing.rawProgress,{size:0,offset:0,issue:0,reason:'',part:2});
  console.log('PASS: %s archive search, 105 entries on 27 pages, exclusive cursors and duplicate paths',volume);
 }else if(scenario==='archive'){
  assert.equal(session.catalog.length,0);
  const root='/sdcard/LFRFID';
  const top=await listPageInfo(link,root);
  assert.equal(top.hasMore,false);assert.equal(top.entries.length,3);
  const folder=top.entries.find(row=>row.directory).name;
  assert.equal(folder,'Café');
  const nested=await listPageInfo(link,root+'/'+folder);
  assert.equal(nested.hasMore,false);assert.equal(nested.entries.length,1);
  assert.equal(nested.entries[0].name,'Histórico.RFID');
  const file=rfidFileRequest(root+'/'+folder,nested.entries[0].name);
  const browse={operation:'search',archive:true,query:'.'};
  const matches=await run(browse);
  const psk={folder:'',name:'Sample.PsK.raw'};
  assert.deepEqual(matches.paths,[psk,{folder:'',name:'Sample.ask.RAW'},{folder,name:file.name}]);
  assert.equal(matches.more,false);
  assert.deepEqual((await run({...browse,...matches.paths[0]})).paths,matches.paths.slice(1));
  assert.deepEqual((await run({...browse,query:'Faltando'})).paths,[]);
  assert.deepEqual((await run({...browse,archive:false})).paths,[]);
  const stat=await link.command(0,0x41,new TextEncoder().encode(root+'/'+folder+'/'+file.name));
  assert.equal(stat[0],1);assert.equal(stat[1],0);
  assert.equal(new DataView(stat.buffer).getUint32(2,true),nested.entries[0].size);
  const info=await run(file);
  assert.match(info.report,/^RFID  Indala26\nLegacy I40134 converted\nSize  \d+ bytes\nModified\n/);
  assert.doesNotMatch(info.report,/00 00|Preserve this comment|Data:/);
  assert.equal((await run({...file,archive:false},false)).error,0x105);
  assert.equal((await run({...file,name:'No.RFID'},false)).error,0x105);
  const sample=top.entries.find(row=>row.name==='Sample.ask.RAW');
  assert.equal(sample.name,'Sample.ask.RAW');assert.equal(sample.size,28);
  const raw=rfidFileRequest('/sdcard/lfrfid/',sample.name);
  const header=await run({...raw,operation:'fileInfo'});
  assert.match(header.report,/^Header  RAW v1\nSize  28 bytes/);
  assert.match(header.report,/\nBody  Not checked$/);
  const stats=await run(raw);
  assert.deepEqual(stats.rawProgress,{size:28,offset:28,issue:0,reason:''});
  assert.match(stats.report,/^Carrier  62500 Hz\nDuty  25.0%\nBlocks  1\nPairs  2\n/);
  assert.equal((await run({...raw,archive:false},false)).error,0x105);
  const second=await run({...raw,name:psk.name});
  assert.match(second.report,/\nBlocks  2\nPairs  4\n/);
  const paired=await run({...raw,operation:'rawPair'});
  assert.deepEqual(paired.rawProgress,{size:36,offset:36,issue:0,reason:'',part:2});
  assert.equal(paired.report,'ASK (.ask.raw)\n'+stats.report+'\nPSK (.psk.raw)\n'+second.report);
  assert.equal((await run({...raw,operation:'rawPair',name:psk.name})).report,paired.report);
  assert.equal((await run({...raw,operation:'rawPair',name:'SAMPLE.PSK.RAW'})).report,paired.report);
  assert.equal((await run({...raw,operation:'rawPair',archive:false},false)).error,0x105);
  for(const item of [info,header,stats,second,paired]){
   assert.equal(item.pulses,0);assert.equal(item.record,null);
  }
  assert.equal((await run(file)).report,info.report);
  console.log('PASS: %s archive card, metadata, paired ASK/PSK statistics, no library creation and remount',volume);
 }else if(scenario==='historical'){
  await checkHistoricalFile();
 }else if(scenario==='full'){
  await run({operation:'prepare'});
  await checkFullVolume();
 }else{
  await run({operation:'prepare'});
  await checkLibrary();
 }
}catch(error){
 // Preserve the failing operation when the volume also detects leftover files at teardown.
 console.error(error);
 throw error;
}finally{
 session.dispose();
 worker.stdin.end();
 const [code,signal]=await finished;
 assert.equal(signal,null);
 assert.equal(code,0);
}
