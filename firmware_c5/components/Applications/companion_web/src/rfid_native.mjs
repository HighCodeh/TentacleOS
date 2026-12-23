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

const CATEGORY=0x13,START=0x20,POLL=0x21,STOP=0x22,CATALOG=0x23,ADJUST=0x24,SUGGEST=0x25,TIMER=0x26;
const VERSION=1,CATALOG_LABELS=2,FOLDER_VERSION=2,ARCHIVE_VERSION=3,ARCHIVE_ROOT_ID=1,NAME_STYLE_VERSION=2,MAX_DATA=32,MAX_NAME=63,MAX_TIME=120000;
const POLL_EXTENDED=2,POLL_BRIEF=3,POLL_EVENTS=4,POLL_SUMMARY=5,POLL_TUNE=6,POLL_ISO=7,EVENT_LIMIT=8,MAX_BRIEF=39,READ_ACTIVITY_SIZE=8,PHASE_MS=2000,SENSE_PULSES=128;
export const RFID_PAGE_SIZE=8,RFID_PATH_PAGE_SIZE=4,RFID_SCAN_MAX=4096;
export const RFID_FAVORITE_MAX=32;
const FAVORITE_ACTIONS=['list','pin','unpin','up','down'];
const WINDOW_MS=100,MAX_TUNE_LEAD=2;
const TIMER_BYTES=6,PER_THOUSAND=1000;
const TIMER_CLOCK=80000000,TIMER_TICKS=256,PREVIEW_SIZE=24;
const TIMER_DECIMALS=4,TIMER_SCALE=10**TIMER_DECIMALS;
const BUSY=1,UNSUPPORTED=3,INVALID_ARGUMENT=4;
const POLL_RAW=8,RAW_PROGRESS_SIZE=9,RAW_LIMIT=4*1024*1024,RAW_HEADER=20,RAW_DATA=24;
const POLL_FILE=9,FILE_PROBLEM_SIZE=3,FILE_TEXT_MAX=512,FILE_SYNTAX=4,EDIT_PROTOCOL=8;
const FILE_PROBLEMS=['','Legacy I40134 conversion required','Unsupported version','Unknown protocol',
 'Invalid file format','Wrong data length','Wrong I40134 length','Embedded NUL','Protocol mismatch'];
const RAW_ISSUES=['','Short header','Bad signature','Unsupported RAW file version','Invalid carrier',
 'Invalid duty','Bad block limit','Missing body','Short block header','Bad block length',
 'Short block','Counter overflow','Invalid counter','Short counter','Incomplete pair'];
const utf8=new TextEncoder(),text=new TextDecoder('utf-8',{fatal:true,ignoreBOM:true});
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
export const RFID_READ_EVENTS=['','ASK started','PSK started','Signal detected','Signal ended',
 'Confirming','Confirmation ended','Read complete'];
export const RFID_NAME_STYLES=['Token','Date last','Date first','Words last','Words first'];
export const RFID_OPERATIONS={read:0,emulate:1,write:2,save:3,load:4,list:5,delete:6,rename:7,edit:8,info:9,signal:10,layout:11,config:12,detect:13,tune:14,prepare:15,locate:16,rawList:17,rawAnalyze:18,fileInfo:19,search:20,createFolder:21,move:22,favorites:23,rawRename:24,rawDelete:25,rawLocate:26,rawPair:27,rawCapture:28,rawEmulate:29,em4305Read:30,em4305Write:31};
export const RFID_STAGES=['Idle','Starting','Reading','Emulating','Writing','Verifying','Stopping','Completed','Cancelled','Failed'];
const view=bytes=>new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
function requireBytes(bytes,min){if(!(bytes instanceof Uint8Array)||bytes.length<min)throw Error('Incomplete RFID response.');}
function filename(name,{empty=false,extension='.rfid'}={}){
 if(typeof name!=='string'||(!name&&!empty)||utf8.encode(name).length>MAX_NAME||text.decode(utf8.encode(name))!==name||
    (name&&(name.startsWith('.')||!(extension==='.rfid'?name.toLowerCase():name).endsWith(extension)||/[\x00-\x1f\x7f/\\:"*?<>|]/.test(name))))throw Error(`Choose a direct ${extension} filename (up to 63 UTF-8 bytes).`);
 return utf8.encode(name);
}
function rawFilename(name){
 if(typeof name!=='string'||name.startsWith(' ')||name.includes('/')||!name.toLowerCase().endsWith('.raw'))
  throw Error('Choose a direct .raw filename.');
 return folderBytes(name);
}
const RAW_SUFFIXES=['','.ask.raw','.psk.raw'];
export function rfidRawPairFile(name,part=0){
 if(typeof name!=='string'||!Number.isInteger(part)||part<0||part>=RAW_SUFFIXES.length)return null;
 const lower=foldAscii(name);
 const selected=RAW_SUFFIXES.findIndex((suffix,i)=>i>0&&lower.endsWith(suffix));
 if(selected<1)return null;
 try{rawFilename(name);}catch{return null;}
 return !part||part===selected?name:name.slice(0,-RAW_SUFFIXES[selected].length)+RAW_SUFFIXES[part];
}
function folderBytes(folder){
 if(typeof folder!=='string'||utf8.encode(folder).length>MAX_NAME||text.decode(utf8.encode(folder))!==folder||
    (folder&&folder.split('/').some(part=>!part||/^[. ]|[. ]$|[\x00-\x1f\x7f\\:"*?<>|]/.test(part))))
  throw Error('Invalid RFID folder. Use up to 63 UTF-8 bytes under /sdcard/rfid.');
 return utf8.encode(folder);
}
function cursorBytes(name){
 if(typeof name!=='string'||name.includes('/'))throw Error('Invalid RFID cursor.');
 return name.toLowerCase().endsWith('.rfid')?filename(name):folderBytes(name);
}
const foldAscii=value=>value.replace(/[A-Z]/g,letter=>letter.toLowerCase());
export const rfidPathKey=value=>value.replace(/[A-ZÄÅÆÇÉÑÖÜΣΦ]/g,letter=>letter.toLowerCase());
function writableFolder(folder){
 const bytes=folderBytes(folder);
 if(foldAscii(folder).split('/').includes('assets'))throw Error('Reserved RFID folder.');
 return bytes;
}
function visibleFile(folder,name){
 folderBytes(folder);
 if(folder.split('/').includes('assets'))throw Error('Hidden RFID folder.');
 return typeof name==='string'&&name.toLowerCase().endsWith('.raw')?rawFilename(name):filename(name);
}
function rfidDirectory(directory){
 if(typeof directory!=='string'||!directory.startsWith('/sdcard/'))return null;
 const [root,...parts]=directory.slice('/sdcard/'.length).replace(/\/$/,'').split('/');
 const archive=foldAscii(root)==='lfrfid';
 if((!archive&&foldAscii(root)!=='rfid')||parts.includes(''))return null;
 const folder=parts.join('/');
 try{writableFolder(folder);}catch{return null;}
 return {archive,folder};
}
export function rfidFileListHint(directory,error){
 if(error?.deviceStatus!==UNSUPPORTED)return '';
 const location=rfidDirectory(directory);
 if(!location)return '';
 const action=location.archive?'Browse archive':'Search library';
 return 'Files cannot show this page. Each filename must fit in 255 UTF-8 bytes. '+
  'For supported files, open LF RFID, expand Search RFID files and choose '+action+'.';
}
export function rfidFileRequest(directory,name){
 const location=rfidDirectory(directory);
 if(!location||typeof name!=='string')return null;
 const {archive,folder}=location;
 try{visibleFile(folder,name);}catch{return null;}
 const request={operation:foldAscii(name).endsWith('.raw')?'rawAnalyze':'fileInfo',folder,name};
 if(archive)request.archive=true;
 return request;
}
function favoriteBytes(favorite,folder,name){
 const action=FAVORITE_ACTIONS.indexOf(favorite?.action);
 const page=favorite?.page===undefined?0:favorite.page;
 if(action<0||!Number.isInteger(page)||page<0||page>=RFID_FAVORITE_MAX/RFID_PATH_PAGE_SIZE||
    (action?page!==0:folder!==''||name!==''))throw Error('Invalid RFID favorite action or page.');
 if(action){writableFolder(folder);visibleFile(folder,name);}
 return Uint8Array.of(action,page);
}
function checkFavoritePage(favorite,folder,name,paths,position,total,more){
 const {action}=favorite,selected=position%RFID_PATH_PAGE_SIZE,start=position-selected;
 const remaining=total-start;
 if(total>RFID_FAVORITE_MAX||(total?position>=total:position||!['list','unpin'].includes(action))||
    (action==='list'&&position!==(favorite.page??0)*RFID_PATH_PAGE_SIZE)||
    (action==='down'&&!position)||(action==='up'&&position+1===total)||
    paths.length!==Math.min(remaining,RFID_PATH_PAGE_SIZE)||more!==(remaining>RFID_PATH_PAGE_SIZE))
  throw Error('Invalid RFID favorites page.');
 const seen=new Set();
 for(const [i,path] of paths.entries()){
  writableFolder(path.folder);
  const id=rfidPathKey(path.folder+'/'+path.name);
  if(seen.has(id)||(action!=='list'&&((id===rfidPathKey(folder+'/'+name))!==(action!=='unpin'&&selected===i))))
   throw Error('Unexpected RFID favorite.');
  seen.add(id);
 }
 return {action,position,total};
}
function searchBytes(query,folder,entry){
 if(typeof query!=='string'||!query||utf8.encode(query).length>MAX_NAME||
    text.decode(utf8.encode(query))!==query||/[\x00-\x1f\x7f/\\:"*?<>|]/.test(query))
  throw Error('Enter part of a filename (up to 63 UTF-8 bytes).');
 if(entry!==''){
  visibleFile(folder,entry);
  if(!foldAscii(entry).includes(foldAscii(query)))throw Error('Invalid RFID search cursor.');
 }else if(folder!=='')throw Error('Missing RFID search cursor.');
 return utf8.encode(query);
}
// Match strcmp on the UTF-8 basenames returned by the P4.
function follows(previous,next){
 const a=utf8.encode(previous),b=utf8.encode(next);
 for(let i=0;i<Math.min(a.length,b.length);i++)if(a[i]!==b[i])return a[i]<b[i];
 return a.length<b.length;
}
export function parseRfidCatalog(bytes){
 requireBytes(bytes,2);if(![VERSION,CATALOG_LABELS].includes(bytes[0])||bytes[1]!==26)throw Error('Unsupported RFID catalog.');
 const result=[];let offset=2;
 for(let i=0;i<bytes[1];i++){
  if(offset+4>bytes.length)throw Error('Truncated RFID catalog.');
  const [id,size,flags,length]=bytes.subarray(offset,offset+4);offset+=4;
  if(id!==i||!size||size>MAX_DATA||!flags||flags>3||!length||length>20||offset+length>bytes.length)throw Error('Invalid RFID catalog entry.');
  const name=text.decode(bytes.subarray(offset,offset+length));offset+=length;
  if(/[\x00-\x1f\x7f]/.test(name)||result.some(item=>item.name===name))throw Error('Invalid RFID protocol name.');
  const entry={id,size,name,ask:!!(flags&1),psk:!!(flags&2)};
  if(bytes[0]===CATALOG_LABELS){
   if(offset>=bytes.length)throw Error('Missing RFID display label.');
   const n=bytes[offset++];
   if(n>=40||offset+n>bytes.length)throw Error('Invalid RFID label length.');
   entry.label=n?text.decode(bytes.subarray(offset,offset+n)):name;offset+=n;
   if((n&&!entry.label.endsWith(' '+name))||/[\x00-\x1f\x7f]/.test(entry.label))
    throw Error('Invalid RFID label.');
  }
  result.push(entry);
 }
 if(offset!==bytes.length)throw Error('Trailing RFID catalog data.');return result;
}
function validDrive(hz,duty){
 return Number.isInteger(hz)&&hz>=62500&&hz<=140000&&Number.isInteger(duty)&&duty>=100&&duty<=900;
}
function encodeDrive(hz,duty){
 if(!validDrive(hz,duty))throw Error('Use 62500–140000 Hz and a duty of 100–900 per thousand.');
 const bytes=new Uint8Array(6),v=view(bytes);
 v.setUint32(0,hz,true);v.setUint16(4,duty,true);return bytes;
}
function validTicks(divider,high){
 return Number.isInteger(divider)&&divider>=571&&divider<=1280&&Number.isInteger(high)&&high>=26&&high<=230;
}
function timerDecimal(numerator,denominator){
 // The largest scaled numerator is 8e11, within exact integer range. Round ties to even.
 const scaled=numerator*TIMER_SCALE,twice=2*(scaled%denominator);
 let units=Math.floor(scaled/denominator);
 if(twice>denominator||(twice===denominator&&units%2))units++;
 return (units/TIMER_SCALE).toFixed(TIMER_DECIMALS);
}
export function formatRfidTimer(preview){
 const {divider,high}=preview??{};
 if(!validTicks(divider,high))throw Error('Invalid RFID timer ticks.');
 return {hz:timerDecimal(TIMER_CLOCK,divider),dutyPercent:timerDecimal(high*100,TIMER_TICKS)};
}
function parseTimerPreview(header,bytes){
 requireBytes(bytes,PREVIEW_SIZE);
 const v=view(bytes),hz=v.getUint32(8,true),duty=v.getUint16(12,true);
 const timerHz=v.getUint32(14,true),timerDuty=v.getUint16(18,true);
 const divider=v.getUint16(20,true),high=v.getUint16(22,true);
 if(bytes.length!==PREVIEW_SIZE||header.some((b,i)=>bytes[i]!==b)||!validDrive(hz,duty)||
    !validTicks(divider,high)||divider!==Math.round(TIMER_CLOCK/hz)||timerHz!==Math.round(TIMER_CLOCK/divider)||
    high!==Math.round(duty*TIMER_TICKS/PER_THOUSAND)||timerDuty!==Math.round(high*PER_THOUSAND/TIMER_TICKS)||
    (header[1]?(divider!==v.getUint32(2,true)||high!==v.getUint16(6,true)||
                hz!==Math.min(140000,timerHz)||duty!==timerDuty):
               (hz!==v.getUint32(2,true)||duty!==v.getUint16(6,true))))throw Error('Invalid RFID timer preview.');
 return {hz,duty,timerHz,timerDuty,divider,high};
}
function defaultTime(operation){
 if(operation==='detect')return 5000;
 if(operation==='tune')return 15000;
 return ['layout','prepare','locate','rawLocate','rawList','rawAnalyze','rawPair','fileInfo','search','createFolder','move','favorites','rawRename','rawDelete'].includes(operation)?0:30000;
}
export function encodeRfidRequest({operation,protocol=255,target=0,timeout=defaultTime(operation),data=new Uint8Array(),name='',destination:provided,hz,duty,folder,query,favorite,archive=false},catalog){
 if(typeof archive!=='boolean'||(archive&&!['fileInfo','rawAnalyze','rawPair','search','rawCapture','rawEmulate'].includes(operation)))
  throw Error('The RFID archive browser supports search, file information, RAW statistics and RAW capture only.');
 const locating=operation==='locate'||operation==='rawLocate';
 if(locating&&!name)throw Error('Enter an exact filename or folder name.');
 const destination=provided===undefined?'':provided;
 const op=RFID_OPERATIONS[operation],record=['emulate','write','save','edit','info'].includes(operation);
 const rawRadio=operation==='rawCapture'||operation==='rawEmulate';
 const memory=operation==='em4305Read'||operation==='em4305Write';
 const group=protocol===253||protocol===254,signal=operation==='signal';
 const favorites=operation==='favorites';
 const search=operation==='search',inspect=favorites||search||['rawList','rawAnalyze','rawPair','fileInfo'].includes(operation);
 if(operation==='rawPair'&&!rfidRawPairFile(name))throw Error('Choose an .ask.raw or .psk.raw file.');
 if(operation==='rawCapture' && !foldAscii(name).endsWith(protocol===254?'.psk.raw':'.ask.raw'))
  throw Error('RAW capture filename must match its ASK or PSK mode.');
 if(!Object.hasOwn(RFID_OPERATIONS,operation)||typeof operation!=='string'||!Number.isInteger(protocol)||(protocol!==255&&!group&&!catalog[protocol])||
    (!favorites&&favorite!==undefined)||(group&&!signal&&operation!=='read'&&!rawRadio)||(signal&&!group)||(!search&&query!==undefined)||
    (locating&&(protocol!==255||target!==0||timeout!==0||!name||destination!==''))||
    (inspect&&(protocol!==255||target!==0||timeout!==0||destination!==''))||
    (operation==='prepare'&&(protocol!==255||target!==0||timeout!==0||name!==''||destination!==''))||
    (operation==='layout'&&(!catalog[protocol]||target!==0||timeout!==0))||
    (operation!=='tune'&&(hz!==undefined||duty!==undefined))||
    (['detect','tune'].includes(operation)&&(protocol!==255||target!==0||!timeout||timeout%100))||
    (operation==='config'&&(protocol!==255||target!==1||timeout!==0))||
    (rawRadio&&((operation==='rawCapture'&&!group)||(operation==='rawEmulate'&&protocol!==255)||target!==0||!archive||!name||!timeout))||
    (memory&&((protocol!==255)||(target!==1)||!timeout||data.length!==(operation==='em4305Write'?9:5)||name||folder!==undefined||destination!==''))||
    !Number.isInteger(target)||target<0||target>1||!Number.isInteger(timeout)||timeout<0||timeout>MAX_TIME||
    (['read','write','signal'].includes(operation)&&timeout===0)||!(data instanceof Uint8Array)||data.length>MAX_DATA)
  throw Error('Invalid RFID operation.');
 if(record&&(!catalog[protocol]||data.length!==catalog[protocol].size))throw Error('Enter the complete data for the selected protocol.');
 if(!record&&!memory&&data.length)throw Error('Unexpected RFID record.');
 const move=operation==='move',create=operation==='createFolder';
 const rawRename=operation==='rawRename',rawChange=rawRename||operation==='rawDelete';
 if(move||create||rawChange){
  if(protocol!==255||target||timeout)throw Error('Invalid RFID folder operation.');
  if(create&&(!folder||name!==''||destination!==''))throw Error('Enter a new folder under /sdcard/rfid.');
  if((move||rawChange)&&folder===undefined)folder='';
  writableFolder(folder);
  if(rawRename){
   rawFilename(name);rawFilename(destination);
   if(rfidPathKey(name)===rfidPathKey(destination))throw Error('Choose a different RAW filename.');
  }
  if(move){
   visibleFile(folder,name);writableFolder(provided);
   if(rfidPathKey(folder)===rfidPathKey(destination))throw Error('Choose a different destination folder.');
  }
 }
 const hasName=inspect||move||rawChange||locating||rawRadio||['save','load','delete','list','edit','rename','signal'].includes(operation);
 const listing=operation==='list'||locating||operation==='rawList';
 if((inspect||locating||rawRadio)&&folder===undefined)folder='';
 const scoped=folder!==undefined;
 if(scoped&&!create&&!move&&!rawChange&&(!hasName||signal||target!==0||(!folder&&!listing&&!inspect&&!rawRadio)))throw Error('Unexpected RFID folder.');
 const path=archive?writableFolder(folder):scoped?folderBytes(folder):new Uint8Array();
 const raw=rawChange||operation==='rawAnalyze'||operation==='rawPair'||rawRadio||((operation==='fileInfo'||move||favorites)&&typeof name==='string'&&name.toLowerCase().endsWith('.raw'));
 const nameBytes=!hasName?new Uint8Array():raw?rawFilename(name):scoped&&(listing||search)?cursorBytes(name):
    filename(name,{empty:operation==='list'||signal||favorites,extension:signal?'.txt':'.rfid'});
 if((!hasName&&name)||(!move&&!rawRename&&operation!=='rename'&&destination!==''))throw Error('Unexpected RFID filename.');
 const payload=favorites?favoriteBytes(favorite,folder,name):move?folderBytes(destination):
  rawRename?rawFilename(destination):search?searchBytes(query,folder,name):operation==='rename'?filename(destination):
  operation==='tune'?encodeDrive(hz,duty):data;
 const bytes=new Uint8Array(12+payload.length+nameBytes.length+path.length);
 bytes.set([archive?ARCHIVE_VERSION:scoped?FOLDER_VERSION:VERSION,op,protocol,target]);
 view(bytes).setUint32(4,timeout,true);
 if(archive)bytes[11]=ARCHIVE_ROOT_ID;
 bytes[8]=payload.length;bytes[9]=nameBytes.length;bytes[10]=path.length;
 bytes.set(payload,12);bytes.set(nameBytes,12+payload.length);bytes.set(path,12+payload.length+nameBytes.length);return bytes;
}
function parseReadActivity(bytes,offset,flags){
 if(bytes.length!==offset+READ_ACTIVITY_SIZE)throw Error('Invalid RFID read activity size.');
 const v=view(bytes),pulses=v.getUint32(16,true),signalStarts=v.getUint32(offset,true);
 const askStarts=bytes[offset+4],pskStarts=bytes[offset+5],candidateStarts=bytes[offset+6],lastMode=bytes[offset+7];
 const phases=askStarts+pskStarts,stage=bytes[1];
 if(phases>Math.ceil(MAX_TIME/PHASE_MS)||candidateStarts>Math.min(phases,pulses)||
    signalStarts>Math.floor(pulses/SENSE_PULSES)||
    (!phases&&(lastMode||pulses||stage===2))||(phases&&(stage===1||![1,2].includes(lastMode)))||
    (lastMode===1&&!askStarts)||(lastMode===2&&!pskStarts)||
    (askStarts&&(askStarts!==pskStarts+(lastMode===1?1:0)))||
    (flags&&(lastMode!==(flags&3)||((flags&16)?!askStarts:askStarts&&pskStarts)))||
    ((flags&4)&&!signalStarts)||((flags&8)&&!candidateStarts)||
    (stage===7?!candidateStarts:bytes[21]||(!flags&&bytes[20])))
  throw Error('Inconsistent RFID read activity.');
 return {signalStarts,askStarts,pskStarts,candidateStarts,lastMode};
}
function parseReadHistory(bytes,offset,activity,flags,done){
 if(offset+4>bytes.length)throw Error('Missing RFID event count.');
 const count=view(bytes).getUint32(offset,true),events=Array.from(bytes.subarray(offset+4));
 const {askStarts,pskStarts,signalStarts,candidateStarts}=activity;
 let signal=!!(flags&4),candidate=!!(flags&8),seenCandidate=false;
 const expected=askStarts+pskStarts+2*(signalStarts+candidateStarts)-Number(signal)-Number(candidate)+Number(done);
 if(count!==expected||events.length!==Math.min(count,EVENT_LIMIT))throw Error('Invalid RFID event count.');
 // Walk the retained suffix backwards, starting from the live flags and phase totals.
 let ask=askStarts,psk=pskStarts,signals=signalStarts,candidates=candidateStarts;
 for(let i=events.length-1;i>=0;i--){
  const event=events[i];
  if(!ask&&!psk||!RFID_READ_EVENTS[event]||(event===7)!==(done&&i===events.length-1))
   throw Error('Invalid RFID read event.');
  if(event===1||event===2){
   if(signal||candidate||event!==(ask>psk?1:2))throw Error('Invalid RFID phase event.');
   if(event===1)ask--;else psk--;
   seenCandidate=false;
  }else if(event===3||event===4){
   if(signal!==(event===3))throw Error('Invalid RFID signal event.');
   if(signal)signals--;
   signal=!signal;
  }else if(event===5||event===6){
   if(candidate!==(event===5)||seenCandidate)throw Error('Invalid RFID confirmation event.');
   if(candidate){candidates--;seenCandidate=true;}
   candidate=!candidate;
  }
  if(signals<Number(signal)||candidates<Number(candidate)||candidates>ask+psk-Number(seenCandidate))
   throw Error('Inconsistent RFID event totals.');
 }
 return {count,events};
}
function rawPositionValid(size,offset,issue,stage,error){
 if(size>RAW_LIMIT||offset>size||issue>=RAW_ISSUES.length)return false;
 if(!issue){
  if(stage===7)return size>=RAW_DATA+2&&offset===size;
  return !size||(stage===1&&offset>=RAW_DATA&&offset<size);
 }
 if(stage!==9||!size||error!==(issue===3?0x106:0x108))return false;
 if(issue===1)return size<RAW_HEADER&&offset===size;
 if(size<RAW_HEADER)return false;
 if(issue<=6)return offset===(issue-2)*4;
 switch(issue){
  case 7:return size===RAW_HEADER&&offset===size;
  case 8:return size>RAW_HEADER&&offset===size;
  case 9:return offset>=RAW_HEADER&&size-offset>=4;
  case 10:return size>=RAW_DATA&&offset===size;
  case 11:return offset>=RAW_DATA+4&&offset<size;
  case 12:return offset>RAW_DATA&&offset<size;
  case 13:case 14:return offset>RAW_DATA;
  default:return false;
 }
}
export function parseRfidStatus(bytes,ticket,catalog,{folder,entry,query,favorite,archive=false,readActivity=false,timerFeedback=false,withRawProgress=false,
 tuneProgress=false,withBrief=false,readEvents=false,animalSummary=false,isoSummary=false,fileDiagnostics=false}={}){
 requireBytes(bytes,24);const v=view(bytes),flags=bytes[3],length=bytes[21],count=bytes[22];
 const version=fileDiagnostics?POLL_FILE:withRawProgress?POLL_RAW:tuneProgress?POLL_TUNE:isoSummary?POLL_ISO:animalSummary?POLL_SUMMARY:readEvents?POLL_EVENTS:withBrief?POLL_BRIEF:
  readActivity||timerFeedback?POLL_EXTENDED:VERSION;
 const pair=bytes[2]===RFID_OPERATIONS.rawPair;
 if(archive){
  if(!pair&&![RFID_OPERATIONS.search,RFID_OPERATIONS.fileInfo,RFID_OPERATIONS.rawAnalyze,RFID_OPERATIONS.rawCapture,RFID_OPERATIONS.rawEmulate].includes(bytes[2]))
   throw Error('Unexpected RFID archive operation.');
  writableFolder(folder);
 }
 if(bytes[0]!==version||(tuneProgress&&!timerFeedback)||(readEvents&&(!withBrief||!readActivity))||
    (fileDiagnostics&&(withRawProgress||timerFeedback||isoSummary||animalSummary||readActivity||
     bytes[2]!== (withBrief?RFID_OPERATIONS.load:RFID_OPERATIONS.edit)))||
    (withRawProgress&&!pair&&bytes[2]!==RFID_OPERATIONS.rawAnalyze)||
    (isoSummary&&animalSummary)||((isoSummary||animalSummary)&&(!withBrief||readActivity!==readEvents))||
    (withBrief&&bytes[2]!== (readActivity?RFID_OPERATIONS.read:RFID_OPERATIONS.load))||
    (readActivity&&bytes[2]!==RFID_OPERATIONS.read)||(timerFeedback&&bytes[2]!==RFID_OPERATIONS.tune)||
    bytes[1]>=RFID_STAGES.length||bytes[2]>=Object.keys(RFID_OPERATIONS).length||flags>7||!ticket||v.getUint32(4,true)!==ticket||
    length>MAX_DATA||count>RFID_PAGE_SIZE||bytes[23]>1||bytes.length<24+length||
    (!!(flags&2)!==!!length)||(length&&(!catalog[bytes[20]]||catalog[bytes[20]].size!==length)))throw Error('Invalid RFID status.');
 const active=!!(flags&1),stage=bytes[1],operation=bytes[2],submitted=!!(flags&4);
 const error=v.getInt32(8,true),cleanupError=v.getInt32(12,true);
 if(!stage||active!==(stage<7)||(cleanupError&&stage!==6))throw Error('Unconfirmed RFID cleanup.');
 const measurement=operation===RFID_OPERATIONS.detect||operation===RFID_OPERATIONS.tune;
 const reading=operation===RFID_OPERATIONS.read&&stage===2;
 const canReportRecord=operation===RFID_OPERATIONS.write?
   submitted&&stage>=6&&stage!==8:
   stage===7&&[RFID_OPERATIONS.read,RFID_OPERATIONS.load].includes(operation);
 const readFlags=reading?bytes[20]:0;
 if(readFlags&&(readFlags>31||![1,2].includes(readFlags&3)))throw Error('Invalid RFID read progress.');
 if([RFID_OPERATIONS.prepare,RFID_OPERATIONS.createFolder,RFID_OPERATIONS.move,
     RFID_OPERATIONS.rawRename,RFID_OPERATIONS.rawDelete].includes(operation)&&
    (bytes.length!==24||bytes.subarray(16).some(Boolean)))
  throw Error('Unexpected RFID library result.');
 if((stage===2&&!reading&&!measurement&&![RFID_OPERATIONS.signal,RFID_OPERATIONS.config,RFID_OPERATIONS.rawCapture,RFID_OPERATIONS.em4305Read,RFID_OPERATIONS.em4305Write].includes(operation))||
    (stage===3&&operation!==RFID_OPERATIONS.emulate)||(error&&stage!==6&&stage!==9)||
    (submitted&&(operation!==RFID_OPERATIONS.write||stage<4))||
    (length&&!canReportRecord)||
    (stage===7&&(error||([0,2,4].includes(operation)&&!length)))||
    (stage===9&&!error)||([4,5].includes(stage)&&!submitted)||
    (operation===RFID_OPERATIONS.write&&stage===7&&!submitted))
  throw Error('Inconsistent RFID operation result.');
 const favorites=operation===RFID_OPERATIONS.favorites;
 const search=operation===RFID_OPERATIONS.search,rawLocate=operation===RFID_OPERATIONS.rawLocate;
 const rawList=operation===RFID_OPERATIONS.rawList||rawLocate;
 if(rawList||pair||operation===RFID_OPERATIONS.rawAnalyze||operation===RFID_OPERATIONS.fileInfo){
  if(v.getUint32(16,true))throw Error('Unexpected RFID radio data.');
  folderBytes(folder);
  if(rawList&&entry)cursorBytes(entry);
 }
 const locating=operation===RFID_OPERATIONS.locate||rawLocate,listing=locating||operation===RFID_OPERATIONS.list||rawList;
 const folderMask=listing?bytes[20]:0;
 if(folderMask&&(folder===undefined||stage!==7||folderMask>>count))throw Error('Invalid RFID folder flags.');
 let offset=24+length;const files=[],paths=[];
 let favoriteResult;
 if(search||favorites){
  let position,total;
  if(search)searchBytes(query,folder,entry);
  if(favorites){
   const expected=favoriteBytes(favorite,folder,entry);
   if(stage===7){
    requireBytes(bytes,offset+3);
    if(bytes[offset++]!==expected[0])throw Error('Favorite action mismatch.');
    position=bytes[offset++];total=bytes[offset++];
   }
  }
  if(bytes[20]||v.getUint32(16,true)||count>RFID_PATH_PAGE_SIZE||(bytes[23]&&count!==RFID_PATH_PAGE_SIZE))
   throw Error('Invalid RFID path results.');
  const component=()=>{
   const size=bytes[offset++];
   if(size===undefined||size>MAX_NAME||offset+size>bytes.length)throw Error('Truncated RFID path.');
   const part=text.decode(bytes.subarray(offset,offset+size));offset+=size;return part;
  };
  for(let i=0;i<count;i++){
   const path={folder:component(),name:component()};
   visibleFile(path.folder,path.name);
   if(archive)writableFolder(path.folder);
   if(search){
    if(!foldAscii(path.name).includes(foldAscii(query))||
       !(folder===path.folder?follows(entry,path.name):follows(folder,path.folder)))
     throw Error('Search result does not match the requested page.');
    folder=path.folder;entry=path.name;
   }
   paths.push(path);
  }
  if(favorites&&stage===7)favoriteResult=checkFavoritePage(favorite,folder,entry,paths,position,total,!!bytes[23]);
 }
 let location;
 if(locating){
  if(!entry||folder===undefined||v.getUint32(16,true))throw Error('Missing or invalid RFID location context.');
  folderBytes(folder);cursorBytes(entry);
  if(stage===7){
   requireBytes(bytes,offset+3);
   const position=v.getUint16(offset,true),size=bytes[offset+2],index=position%RFID_PAGE_SIZE;
   offset+=3;
   if(size>MAX_NAME||offset+size>bytes.length||!!size!==(position>=RFID_PAGE_SIZE)||index>=count||
      (bytes[23]&&count!==RFID_PAGE_SIZE)||position-index+count+bytes[23]>RFID_SCAN_MAX)
    throw Error('Invalid RFID page position.');
   const cursor=text.decode(bytes.subarray(offset,offset+size));offset+=size;
   if(cursor){
    cursorBytes(cursor);
    if(cursor==='assets')throw Error('Invalid RFID page cursor.');
    if(!cursor.toLowerCase().endsWith(rawLocate?'.raw':'.rfid'))folderBytes(folder?folder+'/'+cursor:cursor);
   }
   location={position,cursor};
  }
 }
 const activity=readActivity?parseReadActivity(withBrief?bytes.subarray(0,offset+READ_ACTIVITY_SIZE):bytes,offset,readFlags):null;
 if(activity)offset+=READ_ACTIVITY_SIZE;
 let brief='';
 if(withBrief){
  const size=bytes[offset++];
  if(size===undefined||size>MAX_BRIEF||offset+size>bytes.length||(!readEvents&&!fileDiagnostics&&offset+size!==bytes.length)||!!size!==(stage===7)||
     !!length!==(stage===7)||(!length&&bytes[20]&&!reading))throw Error('Invalid RFID brief size.');
  brief=text.decode(bytes.subarray(offset,offset+size));offset+=size;
  if(/[^\x20-\x7e]/.test(brief)||brief.trim()!==brief)throw Error('Invalid RFID brief text.');
 }
 let fileProblem;
 if(fileDiagnostics){
  if(bytes.length!==offset+FILE_PROBLEM_SIZE||v.getUint32(16,true)||count||bytes[23])
   throw Error('Invalid RFID file status.');
  const code=bytes[offset],line=v.getUint16(offset+1,true);
  const requiredError=code===EDIT_PROTOCOL?0x102:code<FILE_SYNTAX?0x106:0x108;
  if(code>=FILE_PROBLEMS.length||line>FILE_TEXT_MAX||(!code&&line)||
     (code===EDIT_PROTOCOL&&operation!==RFID_OPERATIONS.edit)||
     (code&&(stage!==9||(!line&&code!==FILE_SYNTAX)||error!==requiredError)))
   throw Error('Invalid RFID file diagnostic.');
  if(code)fileProblem={code,line,reason:FILE_PROBLEMS[code]};
  offset+=FILE_PROBLEM_SIZE;
 }
 const history=readEvents?parseReadHistory(bytes,offset,activity,readFlags,stage===7):null;
 if(history)offset+=4+history.events.length;
 for(let i=0;!search&&!favorites&&i<count;i++){
  if(offset>=bytes.length)throw Error('Truncated RFID files.');const size=bytes[offset++];
  if(!size||size>MAX_NAME||offset+size>bytes.length)throw Error('Invalid RFID filename size.');
  const name=text.decode(bytes.subarray(offset,offset+size));offset+=size;
  if(folderMask&(1<<i)){
   if(name==='assets'||name.includes('/'))throw Error('Invalid RFID folder entry.');
   folderBytes(folder?folder+'/'+name:name);
  }else{
   if(rawList)rawFilename(name);else filename(name);
   if(folder===undefined&&!name.endsWith('.rfid'))throw Error('Invalid RFID legacy filename.');
  }
  if((files.length&&!follows(files.at(-1),name))||(rawList&&!rawLocate&&!files.length&&entry&&!follows(entry,name)))
   throw Error('Invalid RFID filename order.');
  files.push(name);
 }
 if(location&&(files[location.position%RFID_PAGE_SIZE]!==entry||!follows(location.cursor,files[0])))
  throw Error('RFID page does not match the requested entry.');
 let field=null,adjustmentWindow;
 if(measurement){
  requireBytes(bytes,46);
  const hz=v.getUint32(24,true),measured=v.getUint32(28,true),edges=v.getUint32(32,true);
  const duty=v.getUint16(36,true),windows=v.getUint16(38,true),present=bytes[40];
  const inBand=operation===RFID_OPERATIONS.detect?measured>=80000&&measured<=200000:measured>=62500&&measured<=140000;
  const first=v.getUint16(42,true);
  if(first&&(!tuneProgress||stage===1||first<MAX_TUNE_LEAD||first>windows+MAX_TUNE_LEAD||
     (stage===7&&first>windows+1)||first>MAX_TIME/WINDOW_MS))throw Error('Invalid RFID adjustment window.');
  if(tuneProgress)adjustmentWindow=first;
  if(count||bytes[20]||bytes[23]||v.getUint32(16,true)||present>1||bytes[41]||
     (windows>MAX_TIME/WINDOW_MS)||(stage===1&&windows)||(stage===7&&!windows)||
     (!windows&&(measured||edges||present))||!!present!==inBand||
     (operation===RFID_OPERATIONS.tune&&windows?!validDrive(hz,duty):!!(hz||duty)))
   throw Error('Invalid RFID field sample.');
  field={hz,duty,measured,edges,windows,present:!!present};
  offset+=20;
  if(timerFeedback){
   requireBytes(bytes,offset+TIMER_BYTES+2);
   const timerHz=v.getUint32(offset,true),timerDuty=v.getUint16(offset+4,true);
   // Check the reported duty against the actual 256-tick setting, including rounding ties.
   const ticks=Math.round(duty*TIMER_TICKS/PER_THOUSAND);
   if(windows?(Math.abs(timerHz-hz)>Math.ceil(hz/PER_THOUSAND)||
               timerDuty!==Math.round(ticks*PER_THOUSAND/TIMER_TICKS)):!!(timerHz||timerDuty))
    throw Error('Invalid RFID timer feedback.');
   field.timerHz=timerHz;field.timerDuty=timerDuty;
   offset+=TIMER_BYTES;
  }
 }
 let report='',rawProgress;
 if(withRawProgress){
  requireBytes(bytes,offset+RAW_PROGRESS_SIZE);
  const size=v.getUint32(offset,true),position=v.getUint32(offset+4,true),issue=bytes[offset+8];
  if(!rawPositionValid(size,position,issue,stage,error))throw Error('Invalid RAW file position.');
  rawProgress={size,offset:position,issue,reason:RAW_ISSUES[issue]};
  offset+=RAW_PROGRESS_SIZE;
  if(pair){
   requireBytes(bytes,offset+1);
   const part=bytes[offset++];
   if(part>=RAW_SUFFIXES.length||(size&&!part)||(part&&!size&&stage!==9)||(stage===7&&part!==2))
    throw Error('Invalid RAW pair position.');
   rawProgress.part=part;
  }
 }
 if(measurement||pair||[RFID_OPERATIONS.info,RFID_OPERATIONS.signal,RFID_OPERATIONS.layout,RFID_OPERATIONS.config,
   RFID_OPERATIONS.rawAnalyze,RFID_OPERATIONS.fileInfo,RFID_OPERATIONS.em4305Read,RFID_OPERATIONS.em4305Write].includes(operation)){
  if(offset+2>bytes.length)throw Error('Missing RFID report size.');
  const size=v.getUint16(offset,true);offset+=2;
  if(size>=384||offset+size!==bytes.length||!!size!==(stage===7))throw Error('Invalid RFID report size.');
  report=text.decode(bytes.subarray(offset,offset+size));offset+=size;
  if(/[\x00-\x09\x0b-\x1f\x7f]/.test(report))throw Error('Invalid RFID report text.');
 }
 if(bytes[20]&&!length&&!reading&&!folderMask)throw Error('Unexpected RFID status flags.');
 if(offset!==bytes.length||((count||bytes[23])&&(!(listing||search||favorites)||stage!==7))||(!count&&bytes[23]))throw Error('Invalid RFID page.');
 return {stage:bytes[1],label:RFID_STAGES[bytes[1]],operation:bytes[2],active,
  ...(location?{location}:{}),...(search||favorites?{paths}:{}),...(favoriteResult?{favorite:favoriteResult}:{}),...(tuneProgress?{adjustmentWindow}:{}),
  ...(rawProgress?{rawProgress}:{}),...(fileProblem?{fileProblem}:{}),
  submitted,error,cleanupError,report,field,readFlags,activity,brief,history,pulses:v.getUint32(16,true),
  record:length?{protocol:bytes[20],data:bytes.slice(24,24+length)}:null,files,folderMask,more:!!bytes[23]};
}
export class RfidSession{
 constructor(link,{brief=false,readEvents=false,animalSummary=false,isoSummary=false,tuneProgress=false,rawProgress=false,fileDiagnostics=false}={}){
  this.fileDiagnostics=fileDiagnostics;
  this.rawProgress=rawProgress;
  this.tuneProgress=tuneProgress;
  this.isoSummary=isoSummary;
  this.animalSummary=animalSummary||isoSummary;
  this.readEvents=readEvents||this.animalSummary;this.brief=brief||this.readEvents;
  this.link=link;this.tail=Promise.resolve();this.catalog=[];this.pollSupport=new Map();this.ticket=0;this.attempted=false;this.pending=false;this.stopping=false;this.retired=false;this.lost=()=>this.dispose();link.addEventListener?.('disconnected',this.lost);}
 dispose(){
  this.retired=true;this.link.removeEventListener?.('disconnected',this.lost);
  this.clearComparison();
  this.archive=false;this.folder=this.cursor=this.query='';this.favorite=undefined;this.canAdjust=false;this.lastActivity=null;
  this.lastRaw=null;
  this.lastField=null;this.initialDrive=null;this.adjustment=null;this.adjustmentWindow=0;
 }
 clearComparison(){this.expected?.data.fill(0);this.expected=null;}
 queue(action){const result=this.tail.then(action);this.tail=result.catch(()=>{});return result;}
 async command(op,payload){
  if(this.retired||this.link.connected===false)throw Error('RFID connection ended. Reopen after reconnecting.');
  const reply=await this.link.command(CATEGORY,op,payload);
  if(this.retired||this.link.connected===false)throw Error('RFID connection ended. Reopen after reconnecting.');return reply;
 }
 loadCatalog({labels=false}={}){return this.queue(async()=>{
  let reply;
  try{reply=await this.command(CATALOG,labels?Uint8Array.of(CATALOG_LABELS):undefined);}
  catch(error){
   if(!labels||![INVALID_ARGUMENT,UNSUPPORTED].includes(error?.deviceStatus))throw error;
   reply=await this.command(CATALOG);
  }
  return this.catalog=parseRfidCatalog(reply);
 });}
 async previewTimer({hz,duty,divider,high}){
  const ticks=divider!==undefined||high!==undefined;
  if(ticks&&(hz!==undefined||duty!==undefined||!validTicks(divider,high)))
   throw Error('Use divider 571–1280 and 26–230 high ticks.');
  const header=new Uint8Array(8);header[0]=VERSION;
  if(ticks){
   header[1]=1;const v=view(header);v.setUint32(2,divider,true);v.setUint16(6,high,true);
  }else header.set(encodeDrive(hz,duty),2);
  return this.queue(async()=>{
   if(this.stopping)throw Error('Stop in progress.');
   let reply;
   try{reply=await this.command(TIMER,header);}
   catch(error){
    if([INVALID_ARGUMENT,UNSUPPORTED].includes(error?.deviceStatus))
     throw Error('Timer preview unavailable on this firmware.');
    throw error;
   }
   return parseTimerPreview(header,reply);
  });
 }
 suggestName(protocol,style=0){
  return this.queue(async()=>{
   if(!Number.isInteger(protocol)||!this.catalog[protocol])throw Error('Choose a protocol to suggest a filename.');
   if(!Number.isInteger(style)||style<0||style>=RFID_NAME_STYLES.length)throw Error('Invalid filename style.');
   const header=style?Uint8Array.of(NAME_STYLE_VERSION,protocol,style):Uint8Array.of(VERSION,protocol);
   let bytes;
   try{bytes=await this.command(SUGGEST,header);}
   catch(error){
    if(style&&[INVALID_ARGUMENT,UNSUPPORTED].includes(error?.deviceStatus))
     throw Error('This firmware does not support the selected name style. Try Token.');
    if((style===1||style===2)&&error?.deviceStatus===BUSY)
     throw Error('Check the Highboy clock or choose another name style.');
    throw error;
   }
   requireBytes(bytes,header.length+1);
   if(header.some((byte,i)=>bytes[i]!==byte)||bytes.length>MAX_NAME+header.length)
    throw Error('Invalid RFID filename response.');
   const name=text.decode(bytes.subarray(header.length));filename(name);
   return name;
  });
 }
 payload(){const p=new Uint8Array(4);view(p).setUint32(0,this.ticket,true);return p;}
 start(request){
  if(this.attempted||this.pending||this.stopping||this.retired)return Promise.reject(Error('Stop the previous RFID operation first.'));
  let payload;try{payload=encodeRfidRequest(request,this.catalog);}catch(error){return Promise.reject(error);}
  this.clearComparison();
  this.pending=true;this.ticket=0;this.operation=payload[1];this.canAdjust=false;
  this.lastRaw=null;
  this.lastActivity=null;
  this.lastField=null;this.initialDrive=null;this.adjustment=null;this.adjustmentWindow=0;
  if(this.operation===RFID_OPERATIONS.tune){
   const v=view(payload);
   this.initialDrive={hz:v.getUint32(12,true),duty:v.getUint16(16,true)};
  }
  const timeout=view(payload).getUint32(4,true);
  this.maxWindows=timeout/WINDOW_MS;
  this.reader=payload[2];
  this.maxPhases=Math.ceil(timeout/PHASE_MS);
  this.archive=payload[0]===ARCHIVE_VERSION;
  this.folder=payload[0]!==VERSION?text.decode(payload.subarray(12+payload[8]+payload[9])):undefined;
  this.query=this.operation===RFID_OPERATIONS.search?text.decode(payload.subarray(12,12+payload[8])):undefined;
  this.favorite=this.operation===RFID_OPERATIONS.favorites?{action:FAVORITE_ACTIONS[payload[12]],page:payload[13]}:undefined;
  this.cursor=[RFID_OPERATIONS.favorites,RFID_OPERATIONS.list,RFID_OPERATIONS.locate,RFID_OPERATIONS.rawLocate,RFID_OPERATIONS.rawList,RFID_OPERATIONS.search].includes(this.operation)?
    text.decode(payload.subarray(12+payload[8],12+payload[8]+payload[9])):'';
  this.expected=this.operation===RFID_OPERATIONS.write?{protocol:payload[2],data:payload.slice(12,12+payload[8])}:null;
  return this.queue(async()=>{
   try{
    if(this.stopping||this.retired)throw Error('RFID operation cancelled before start.');
    this.attempted=true;const b=await this.command(START,payload);requireBytes(b,4);
    if(b.length!==4||!view(b).getUint32(0,true))throw Error('RFID start not confirmed. Stop before another operation.');
    this.ticket=view(b).getUint32(0,true);
   }catch(error){
    const code=error?.deviceStatus;
    if(![BUSY,UNSUPPORTED,INVALID_ARGUMENT].includes(code))throw error;
    this.attempted=false;
    if(code===BUSY)throw Error('Highboy is busy. Wait for the current operation to finish.');
    if(payload[1]===RFID_OPERATIONS.rawPair)throw Error('RAW pair analysis unavailable. Check firmware support and file path.');
    if(payload[0]===ARCHIVE_VERSION)throw Error('Cannot inspect /sdcard/lfrfid. Check firmware support and file path.');
    if([RFID_OPERATIONS.rawRename,RFID_OPERATIONS.rawDelete].includes(payload[1]))
     throw Error('RAW file change unavailable. Check firmware support and filename.');
    if([RFID_OPERATIONS.createFolder,RFID_OPERATIONS.move].includes(payload[1]))
     throw Error('Folder operation unavailable. Check firmware support and path names.');
    if(payload[1]===RFID_OPERATIONS.favorites)throw Error('Favorites unavailable. Check firmware support and file path.');
    if(payload[1]===RFID_OPERATIONS.search)throw Error('Search unavailable. Check firmware support and search text.');
    if([RFID_OPERATIONS.rawList,RFID_OPERATIONS.rawAnalyze].includes(payload[1]))
     throw Error('RAW diagnostics unavailable. Check firmware support and filename.');
    if(payload[1]===RFID_OPERATIONS.fileInfo)throw Error('File information unavailable. Check firmware support and filename.');
    if([RFID_OPERATIONS.locate,RFID_OPERATIONS.rawLocate].includes(payload[1]))throw Error('Cannot find entries with this firmware or filename.');
    if(payload[1]===RFID_OPERATIONS.prepare)throw Error('This firmware does not support checking the RFID library.');
    if(code===INVALID_ARGUMENT)throw Error('Invalid RFID request. Check the filename and protocol.');
    if(payload[9])throw Error('Unsupported filename or action. Try an ASCII filename.');
    throw Error('This RFID operation is unsupported.');
   }finally{
    if(!this.ticket)this.clearComparison();
    this.pending=false;
   }
  });
 }
 status(){return this.queue(async()=>{
  this.canAdjust=false;
  if(!this.ticket)throw Error('No acknowledged RFID ticket. Use Stop.');
  const support=this.pollSupport.get(this.operation);
  const read=this.operation===RFID_OPERATIONS.read,load=this.operation===RFID_OPERATIONS.load;
  const tune=this.operation===RFID_OPERATIONS.tune;
  const raw=this.rawProgress&&(this.operation===RFID_OPERATIONS.rawAnalyze||this.operation===RFID_OPERATIONS.rawPair);
  const checkFile=this.fileDiagnostics&&(load||this.operation===RFID_OPERATIONS.edit);
  const highest=checkFile?POLL_FILE:raw?POLL_RAW:tune&&this.tuneProgress?POLL_TUNE:this.isoSummary&&(read||load)?POLL_ISO:
   this.animalSummary&&(read||load)?POLL_SUMMARY:this.readEvents&&read?POLL_EVENTS:
   this.brief&&(read||load)?POLL_BRIEF:read||tune?POLL_EXTENDED:VERSION;
  const preferred=this.catalog[0]?.label!==undefined||(raw&&!this.catalog.length)?highest:VERSION;
  let version=support??preferred,reply;
  for(;;){
   try{
    reply=await this.command(POLL,version===VERSION?this.payload():Uint8Array.of(...this.payload(),version));
    break;
   }catch(error){
    if(version===VERSION||support!==undefined||![INVALID_ARGUMENT,UNSUPPORTED].includes(error?.deviceStatus))throw error;
    version=version===POLL_FILE?(load?POLL_ISO:VERSION):
     version===POLL_ISO?POLL_SUMMARY:version===POLL_TUNE?POLL_EXTENDED:
     version===POLL_SUMMARY?(read?POLL_EVENTS:POLL_BRIEF):
     version===POLL_EVENTS?POLL_BRIEF:version===POLL_BRIEF&&read?POLL_EXTENDED:VERSION;
   }
  }
  const readActivity=version!==VERSION&&read;
  const timerFeedback=version!==VERSION&&tune,tuneProgress=version===POLL_TUNE;
  const state=parseRfidStatus(reply,this.ticket,this.catalog,{
   folder:this.folder,entry:this.cursor,query:this.query,archive:this.archive,favorite:this.favorite,readActivity,timerFeedback,tuneProgress,
   fileDiagnostics:version===POLL_FILE,withRawProgress:version===POLL_RAW,withBrief:(read||load)&&version>=POLL_BRIEF,
   readEvents:read&&version>=POLL_EVENTS,animalSummary:version===POLL_SUMMARY,isoSummary:version===POLL_ISO
  });
  if(state.operation!==this.operation)throw Error('Unexpected RFID operation. Check the current job.');
  if(state.rawProgress){
   const current=state.rawProgress,last=this.lastRaw;
   const nextPart=last?.part===1&&current.part===2;
   if(last&&!nextPart&&((current.part&&current.part!==last.part)||(current.size&&current.size!==last.size)||
      ((current.size||state.stage===1)&&current.offset<last.offset)))
    throw Error('Inconsistent RAW file progress.');
   if(current.size)this.lastRaw={...current};
  }
  if(read&&state.record){
   const entry=this.catalog[state.record.protocol];
   if(this.reader!==255&&!(this.reader===253?entry.ask:this.reader===254?entry.psk:entry.id===this.reader))
    throw Error('RFID record differs from the requested mode.');
  }
  if(readActivity){
   const a=state.activity,prior=this.lastActivity,auto=this.reader===255;
   const selected=this.catalog[this.reader],psk=this.reader===254||(selected?.psk&&!selected.ask);
   const phases=a.askStarts+a.pskStarts;
   if(phases>this.maxPhases||(selected&&phases>1)||
      (state.readFlags&&!!(state.readFlags&16)!==auto)||
      (phases&&(auto?!a.askStarts:psk?a.askStarts:a.pskStarts)))
    throw Error('RFID read activity differs from the requested mode or duration.');
   if(prior&&(state.pulses<prior.pulses||
      ['signalStarts','candidateStarts','askStarts','pskStarts'].some(key=>a[key]<prior[key])))
    throw Error('RFID read activity moved backwards.');
   const h=state.history,previous=prior?.history;
   if(h&&previous){
    const gap=h.count-previous.count;
    const common=h.events.length-gap;
    if(gap<0||common>previous.events.length||h.events.slice(0,Math.max(0,common)).some(
       (code,i)=>code!==previous.events[previous.events.length-common+i]))
     throw Error('RFID event history changed.');
   }
   this.lastActivity={...a,pulses:state.pulses,history:h&&{count:h.count,events:h.events.slice()}};
  }
  if(this.operation===RFID_OPERATIONS.list&&this.cursor&&state.files.length&&!follows(this.cursor,state.files[0]))
   throw Error('RFID file page did not advance beyond its cursor.');
  if(state.operation===RFID_OPERATIONS.write&&state.stage===7&&!this.expected)
   throw Error('Tag unverified. No submitted record for comparison.');
  if(this.expected&&state.stage===7&&(state.record.protocol!==this.expected.protocol||
     state.record.data.length!==this.expected.data.length||
     this.expected.data.some((value,i)=>state.record.data[i]!==value)))
   throw Error('Tag unverified. Readback differs from the submitted record.');
  if(state.field&&state.field.windows>this.maxWindows)throw Error('RFID sample count exceeds the requested duration.');
  if(state.active&&!this.attempted){
   this.attempted=true;
   throw Error('RFID still active after release. Retry Stop.');
  }
  if(state.field){
   const sample=state.field,prior=this.lastField;
   if(prior&&(sample.windows<prior.windows||(sample.windows===prior.windows&&
      Object.keys(prior).some(key=>sample[key]!==prior[key]))))throw Error('Inconsistent RFID sample history.');
   if(tune&&sample.windows){
    const first=state.adjustmentWindow;
    const expected=!this.adjustment||sample.windows===1||first===0?this.initialDrive:
     first>sample.windows?this.adjustment.before:null;
    if(expected&&(sample.hz!==expected.hz||sample.duty!==expected.duty))
     throw Error('RFID sample differs from the selected target.');
   }
   if(tuneProgress){
    const first=state.adjustmentWindow,request=this.adjustment;
    if(first<this.adjustmentWindow||first>this.maxWindows||(!request&&first)||
       (request?.accepted&&(first<=request.after||(request.first!==undefined&&first!==request.first)||
        (sample.windows>=first&&(sample.hz!==request.hz||sample.duty!==request.duty)))))
     throw Error('Inconsistent RFID adjustment history.');
    if(request?.accepted)request.first=first;
    this.adjustmentWindow=first;
   }
   this.lastField={...sample};
  }
  if(preferred!==VERSION)this.pollSupport.set(this.operation,version);
  this.canAdjust=tune&&state.stage===2&&state.active&&!this.stopping&&
   (!tuneProgress||(this.maxWindows>1&&state.field.windows<this.maxWindows));
  if(!state.active)this.attempted=false;return state;
 });}
 async adjust({hz,duty}){
  const ticket=this.ticket;
  const ready=()=>ticket&&this.ticket===ticket&&this.canAdjust&&this.attempted&&
                   !this.stopping&&!this.retired&&this.operation===RFID_OPERATIONS.tune;
  if(!ready()||this.adjusting)throw Error('No active tuning session.');
  const payload=new Uint8Array(10);payload.set(this.payload());payload.set(encodeDrive(hz,duty),4);
  this.adjusting=true;
  try{
   await this.queue(async()=>{
    if(!ready())throw Error('Tuning session ended.');
    this.canAdjust=false;
    const after=this.lastField.windows;
    // A pending change may still be selected before this one, or coalesce with it.
    const before=this.adjustmentWindow>after?null:after?this.lastField:this.initialDrive;
    const request={hz,duty,after,before,accepted:false};
    this.adjustment=request;
    const reply=await this.command(ADJUST,payload);
    requireBytes(reply,4);
    if(reply.length!==4||view(reply).getUint32(0,true)!==ticket)throw Error('Unconfirmed carrier adjustment.');
    request.accepted=true;
   });
  }finally{this.adjusting=false;}
 }
 stop({wait=delay}={}){
  if(this.stopping)return this.stopPromise;
  this.stopping=true;this.canAdjust=false;
  this.stopPromise=this.release(wait).finally(()=>{this.stopping=false;this.stopPromise=null;});
  return this.stopPromise;
 }
 async release(wait){
  await this.tail;
  if(this.retired||!this.link.connected||!this.attempted)return false;
   for(let i=0;i<50;i++){
    const reply=await this.queue(()=>this.command(STOP,this.ticket?this.payload():new Uint8Array()));
    if(!(reply instanceof Uint8Array)||reply.length!==1||reply[0]>1)throw Error('Invalid RFID cleanup response. Retry Stop.');
    if(!reply[0]){this.attempted=false;return true;}await wait(200);
   }
   throw Error('RFID cleanup pending. Retry Stop.');
 }
}
