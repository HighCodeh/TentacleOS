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
import vm from 'node:vm';
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import {encodeIrRename,parseIrCapture,parseIrLibrary,serializeIrCapture,parseIrRaw,serializeIrRawCapture} from '../src/infrared.mjs';
function frame(protocol,address=0,command=0,extended=0,bits=0){
 const data=new Uint8Array(12),view=new DataView(data.buffer);data[0]=protocol;view.setUint32(1,address,true);view.setUint32(5,command,true);data[10]=extended;data[11]=bits;return data;
}
test('IR export uses native parser names and preserves extended NEC and Sony width',()=>{
 for(const [data,name] of [[frame(2),'Samsung32'],[frame(9),'Kaseikyo'],[frame(11),'Pioneer'],[frame(1,1,2,1),'NECext'],[frame(5,1,2,0,20),'SIRC20'],[frame(5,1,2,0,15),'SIRC15'],[frame(1,0x1234),'NECext']])assert.ok(serializeIrCapture(data,'Power').includes('protocol: '+name+'\n'));
 assert.ok(serializeIrCapture(frame(1,0x1234,0x56),'Power').includes('address: 34 12 00 00\ncommand: 56 00 00 00'));
 assert.throws(()=>serializeIrCapture(frame(6),'Power'),/RAW/);
 assert.throws(()=>serializeIrCapture(frame(1),'Power\nprotocol: NEC'),/Invalid/);
 assert.throws(()=>serializeIrCapture(new Uint8Array(9),'Power'),/Invalid/);
});
test('IR library preserves device index and rejects truncated pages',()=>{
 const data=new Uint8Array(25),view=new DataView(data.buffer);view.setUint16(0,40,true);data[2]=1;view.setUint16(3,32,true);data[6]=2;view.setUint32(7,38000,true);data[19]=5;data.set(new TextEncoder().encode('Power'),20);
 const result=parseIrLibrary(data);assert.equal(result.total,40);assert.equal(result.rows[0].index,32);assert.equal(result.rows[0].name,'Power');assert.equal(result.rows[0].protocol,'Samsung');assert.equal(result.rows[0].frequency,38000);
 for(let i=0;i<data.length;i++)assert.throws(()=>parseIrLibrary(data.slice(0,i)));
 const bad=data.slice();bad[2]=33;assert.throws(()=>parseIrLibrary(bad));
 view.setUint16(3,40,true);assert.throws(()=>parseIrLibrary(data));
});

function rawFrame(words,frequency=38000){
 const data=new Uint8Array(6+words.length*2),view=new DataView(data.buffer);
 view.setUint32(0,frequency,true);view.setUint16(4,words.length/2,true);
 words.forEach((word,index)=>view.setUint16(6+index*2,word,true));return data;
}
test('RAW capture preserves timings and merges adjacent levels for native IR files',()=>{
 const data=rawFrame([0x8000|9000,4500,0x8000|560,0x8000|100,560,0]);
 const raw=parseIrRaw(data);assert.equal(raw.count,3);assert.equal(raw.duration,14720);
 assert.deepEqual(raw.pulses,[{level:1,duration:9000},{level:0,duration:4500},{level:1,duration:660},{level:0,duration:560}]);
 const text=serializeIrRawCapture(data,'Power');
 assert.match(text,/type: raw\nfrequency: 38000\nduty_cycle: 0.330000\ndata: 9000 4500 660 560\n$/);
 assert.throws(()=>serializeIrRawCapture(data,'../bad'),/name/);
});
test('RAW rejects missing symbols, zero internal pulses, bad carrier and initial space',()=>{
 for(const data of [new Uint8Array(),rawFrame([10,0x8001]),rawFrame([0x8001,0,0x8001,1]),rawFrame([0x8001,1],0),rawFrame([0x8001,1],100001)])assert.throws(()=>parseIrRaw(data));
 const full=rawFrame(Array.from({length:1024},(_,i)=>i%2?32767:65535));assert.equal(parseIrRaw(full).count,512);
 assert.throws(()=>parseIrRaw(full.slice(0,-1)));
 const padded=new Uint8Array(full.length+1);padded.set(full);assert.throws(()=>parseIrRaw(padded));
 const offset=new Uint8Array(full.length+8);offset.set(full,4);assert.equal(parseIrRaw(offset.subarray(4,4+full.length)).count,512);
});

test('RAW export refuses timings the native file sender cannot represent',()=>{
 assert.throws(()=>serializeIrRawCapture(rawFrame([65535,65535]),'LongMark'),/timing limits/);
 const frame=rawFrame(Array.from({length:32},(_,i)=>i%2?32767:65535));
 assert.throws(()=>serializeIrRawCapture(frame,'LongFrame'),/timing limits/);
 assert.match(serializeIrRawCapture(rawFrame([0x8001,0]),'OneMark'),/data: 1\n$/);
});

test('decoded IR metadata preserves names, byte offsets, flags and Sony width',()=>{
 const source=frame(1,0x1234,0x56,1),padded=new Uint8Array(20);padded.set(source,3);
 assert.deepEqual(parseIrCapture(padded.subarray(3,15)),{protocol:'NEC extended',rows:[
  ['Protocol','NEC extended'],['Address','0x00001234'],['Command','0x00000056'],['Repeat','No']]});
 assert.equal(parseIrCapture(frame(4,1,64)).protocol,'RC5X');
 assert.deepEqual(parseIrCapture(frame(5,1,2,0,20)).rows.at(-1),['Data bits','20']);
 assert.equal(parseIrCapture(source.slice(0,10)).protocol,'NEC extended');
 for(const bad of [new Uint8Array(9),new Uint8Array(11),frame(0),frame(13),frame(1,0,0,2),frame(5,0,0,0,13)])assert.throws(()=>parseIrCapture(bad));
 source[9]=2;assert.throws(()=>parseIrCapture(source));
});
test('actual IR stream ignores retired captures and preserves valid data after malformed events',()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const nodes=new Map();const $=key=>{if(!nodes.has(key))nodes.set(key,{disabled:true});return nodes.get(key);};
 let dispatch,rendered;const messages=[];
 const context=vm.createContext({page:'infrared',isIrCapturing:true,activeRadio:[8,4],lastIRRaw:null,lastIRFrame:null,
  spectrumCommands:{category:9,line:9},parseIrCapture,parseIrRaw,DataView,Uint8Array,$,
  renderTag:(node,rows)=>{rendered=rows;},radioResult:text=>messages.push(text),
  link:{addEventListener:(name,callback)=>{dispatch=callback;}}});
 vm.runInContext(source.slice(source.indexOf("link.addEventListener('stream',event=>{"),source.indexOf("link.addEventListener('disconnected',()=>{isIrCapturing")),context);
 const data=frame(5,0x33,0x55,0,15),emit=payload=>dispatch({detail:{category:8,op:5,payload}});
 emit(data);assert.equal(context.lastIRFrame[0],5);assert.equal($('#ir-save').disabled,false);
 assert.deepEqual(rendered.at(-1),['Data bits','15']);
 emit(new Uint8Array(11));assert.equal(context.lastIRFrame[0],5);assert.match(messages.at(-1),/Invalid/);
 const count=messages.length;context.page='rfid';emit(frame(1));
 context.page='infrared';context.isIrCapturing=false;emit(frame(1));
 context.isIrCapturing=true;context.activeRadio=null;emit(frame(1));
 assert.equal(messages.length,count);assert.equal(context.lastIRFrame[0],5);
});

test('IR rename encodes bounded UTF-8 stems and rejects paths outside native storage',()=>{
 const bytes=encodeIrRename('/sdcard/ir/old.ir','Café');assert.deepEqual([...bytes.slice(0,2)],[3,5]);assert.equal(new TextDecoder().decode(bytes.slice(2)),'oldCafé');
 for(const path of ['/assets/ir/old.ir','/sdcard/ir/nested/old.ir','/sdcard/ir/old.sub'])assert.throws(()=>encodeIrRename(path,'new'));
 for(const name of ['', '../new','new/path','.hidden','new.',' new','new ','x\0y','é'.repeat(16)])assert.throws(()=>encodeIrRename('/sdcard/ir/old.ir',name));
 assert.equal(encodeIrRename('/sdcard/ir/old.IR','n'.repeat(31))[1],31);
});
test('actual IR rename picker invalidates cached file indices and reports checked results',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map(),calls=[],records=[];
 const $=key=>{if(!nodes.has(key))nodes.set(key,{disabled:false,cleared:false,replaceChildren(){this.cleared=true;}});return nodes.get(key);};
 let fail=false,name='new';
 const context=vm.createContext({$,universalCurrent:()=>true,encodeIrRename,burstFiles:[{}],run:fn=>fn(),pickFile:async()=>({name:'old.ir',path:'/sdcard/ir/old.ir'}),requestText:async()=>name,stopRadio:async()=>calls.push('stop'),record:text=>records.push(text),link:{command:async(...args)=>{calls.push(args);if(fail)throw new Error('Rename failed');}}});
 const first=source.indexOf("  $('#ir-rename').onclick=");vm.runInContext(source.slice(first,source.indexOf("  $('#ir-repeat').disabled=",first)),context);
 await $('#ir-rename').onclick();assert.equal(calls[0],'stop');assert.deepEqual(calls[1].slice(0,2),[8,0x25]);assert.equal($('#ir-buttons').cleared,true);assert.equal($('#ir-burst-send').disabled,true);assert.equal(context.burstFiles.length,0);assert.match($('#ir-rename-status').textContent,/new.ir/);
 fail=true;await assert.rejects($('#ir-rename').onclick(),/Rename failed/);assert.equal(records.length,1);assert.equal($('#ir-rename-status').textContent,'Rename failed');
 const count=calls.length;name=null;await $('#ir-rename').onclick();assert.equal(calls.length,count);
});

test('IR start admits early capture events and retains cleanup after a lost acknowledgement',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8'),nodes=new Map();
 const $=key=>{if(!nodes.has(key))nodes.set(key,{value:'1'});return nodes.get(key);};
 let finish;const context=vm.createContext({$,Number,Uint8Array,isIrCapturing:false,activeRadio:null,lastIRFrame:null,lastIRRaw:null,connectionEpoch:1,page:'infrared',run:fn=>fn(),stopRadio:async()=>{},radioResult:()=>{},link:{connected:true,command:()=>new Promise((resolve,reject)=>{finish={resolve,reject};})}});
 const start=source.indexOf("  if($('#ir-read'))");vm.runInContext(source.slice(start,source.indexOf('\n\n}',start)),context);
 let pending=$('#ir-read').onclick();await new Promise(setImmediate);assert.equal(context.isIrCapturing,true);assert.deepEqual(Array.from(context.activeRadio),[8,4]);
 finish.resolve();await pending;assert.equal(context.isIrCapturing,true);
 pending=$('#ir-read').onclick();await new Promise(setImmediate);finish.reject(new Error('ack lost'));await assert.rejects(pending,/ack lost/);assert.equal(context.isIrCapturing,false);assert.deepEqual(Array.from(context.activeRadio),[8,4]);
});
