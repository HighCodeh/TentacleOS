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
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
import {spectrumCommands,parseSpectrumStatus} from '../src/spectrum.mjs';

const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
const protocol=readFileSync(new URL('../../../../../firmware_p4/components/Service/spi_bridge/include/spi_protocol.h',import.meta.url),'utf8');
function operation(name){
 const match=protocol.match(new RegExp(`SPI_ID_SUBGHZ_${name} = SPI_CMD\\(SPI_CAT_SUBGHZ, (0x[0-9A-Fa-f]+)\\)`));
 assert.ok(match, name);return Number(match[1]);
}

test('spectrum browser operations match both firmware protocol headers',()=>{
 assert.equal(spectrumCommands.start,operation('SPECTRUM_START'));
 assert.equal(spectrumCommands.line,operation('SPECTRUM_LINE'));
 assert.equal(spectrumCommands.stop,operation('SPECTRUM_STOP'));
 assert.equal(spectrumCommands.status,operation('SPECTRUM_STATUS'));
 const c5=readFileSync(new URL('../../../../../firmware_c5/components/Service/spi_bridge/include/spi_protocol.h',import.meta.url),'utf8');
 assert.equal(c5,protocol);
});

test('actual analyzer controls send configured start then native stop',async()=>{
 const elements=new Map();const $=key=>{if(!elements.has(key))elements.set(key,{});return elements.get(key);};
 $('#subghz-frequency').value='315000000';$('#spectrum-span').value='2000000';$('#subghz-preset').value='2';
 const commands=[];let resets=0;
 const context=vm.createContext({$,spectrumCommands,Uint8Array,DataView,Number,activeRadio:null,connectionEpoch:1,page:'subghz',
  link:{connected:true,command:async(...args)=>{commands.push(args);}},radioResult:()=>{},
  run:work=>work(),spectrumView:{reset:()=>resets++}});
 const stop=source.slice(source.indexOf('async function stopRadio(){'),source.indexOf('function renderRadioTools(){'));
 vm.runInContext(stop,context);
 const controls=source.slice(source.indexOf("const analyzer=spectrumView"),source.indexOf("    document.querySelector('.tool-controls')",source.indexOf("const analyzer=spectrumView")));
 vm.runInContext(controls,context);
 await $('#spectrum-start').onclick();
 assert.deepEqual(commands[0].slice(0,2),[9,operation('SPECTRUM_START')]);
 const request=commands[0][2],view=new DataView(request.buffer);
 assert.equal(request.length,9);assert.equal(view.getUint32(0,true),315000000);
 assert.equal(view.getUint32(4,true),2000000);assert.equal(request[8],0);assert.equal(resets,1);
 await $('#spectrum-stop').onclick();
 assert.deepEqual(commands[1],[9,operation('SPECTRUM_STOP')]);assert.equal(context.activeRadio,null);
});

test('Sub-GHz format recognition preserves metadata without a fictitious key',()=>{
 let dispatch;
 const messages=[],captures=[];
 const context=vm.createContext({spectrumCommands,DataView,captures,renderCaptures:()=>{},
  decode:bytes=>new TextDecoder().decode(bytes),radioResult:text=>messages.push(text),
  link:{addEventListener:(_,callback)=>{dispatch=callback;}}});
 const handler=source.split("link.addEventListener('stream',event=>{")[1].split("link.addEventListener('disconnected',")[0];
 vm.runInContext("link.addEventListener('stream',event=>{"+handler,context);
 const frame=new Uint8Array(34).subarray(3);
 const view=new DataView(frame.buffer,frame.byteOffset,frame.byteLength);
 view.setUint32(0,7,true);view.setUint32(5,433920000,true);frame[9]=56;frame[19]=11;
 frame[4]=Number(protocol.match(/#define SPI_SUBGHZ_RX_FORMAT_ONLY\s+(\d+)U/)[1]);
 frame.set(new TextEncoder().encode('FramingOnly'),20);
 const send=payload=>dispatch({detail:{category:9,op:operation('RX_FRAME'),payload}});
 send(frame.subarray(0,22));assert.equal(messages.length,0);
 send(frame);assert.equal(captures[0].sequence,7);assert.equal(captures[0].protocol,'FramingOnly');
 assert.match(messages[0],/FramingOnly \/ 56 bits.*433\.920 MHz\nFormat only/);
 assert.doesNotMatch(messages[0],/Key|Serial|Button/);
 frame[4]=1;send(frame);assert.match(messages[1],/Key 0x/);
});

test('actual stream dispatcher renders firmware sweeps only while analyzer owns radio',()=>{
 let dispatch,received=0;
 const context=vm.createContext({spectrumCommands,page:'subghz',activeRadio:[9,8],
  spectrumView:{accept:()=>received++},link:{addEventListener:(_,callback)=>{dispatch=callback;}},notify:()=>assert.fail('Unexpected parser error')});
 const handler=source.split("link.addEventListener('stream',event=>{")[1].split("link.addEventListener('disconnected',")[0];
 vm.runInContext("link.addEventListener('stream',event=>{"+handler,context);
 dispatch({detail:{category:9,op:operation('SPECTRUM_LINE'),payload:new Uint8Array(97)}});
 assert.equal(received,1);
 dispatch({detail:{category:9,op:operation('SPECTRUM_STOP'),payload:new Uint8Array()}});
 context.activeRadio=null;
 dispatch({detail:{category:9,op:operation('SPECTRUM_LINE'),payload:new Uint8Array(97)}});
 context.activeRadio=[9,3];
 dispatch({detail:{category:9,op:operation('SPECTRUM_LINE'),payload:new Uint8Array(97)}});
 assert.equal(received,1);
});

test('failed native stop retains ownership so navigation can retry cleanup',async()=>{
 let attempts=0;
 const context=vm.createContext({activeRadio:[9,spectrumCommands.stop],connectionEpoch:1,page:'subghz',
  link:{connected:true,command:async()=>{if(++attempts===1)throw new Error('Spectrum still stopping');}},
  radioResult:()=>{}});
 vm.runInContext(source.slice(source.indexOf('async function stopRadio(){'),source.indexOf('function renderRadioTools(){')),context);
 await assert.rejects(context.stopRadio(),/still stopping/);
 assert.equal(context.activeRadio[1],spectrumCommands.stop);
 await context.stopRadio();assert.equal(context.activeRadio,null);assert.equal(attempts,2);
});

test('analyzer status validates length, boolean and signed error with byte offsets',()=>{
 const buffer=new Uint8Array(9);buffer.set([1,7,1,0,0],2);
 assert.deepEqual(parseSpectrumStatus(buffer.subarray(2,7)),{polling:true,error:0x107});
 assert.deepEqual(parseSpectrumStatus(Uint8Array.of(0,255,255,255,255)),{polling:false,error:-1});
 assert.throws(()=>parseSpectrumStatus(new Uint8Array(4)),/Invalid/);
 assert.throws(()=>parseSpectrumStatus(new Uint8Array(6)),/Invalid/);
 assert.throws(()=>parseSpectrumStatus(Uint8Array.of(2,0,0,0,0)),/Invalid/);
});
test('actual analyzer polling exposes radio error and requests cleanup without erasing graph',async()=>{
 const messages=[],commands=[],statusLabel={textContent:''};let stops=0;
 const context=vm.createContext({spectrumCommands,parseSpectrumStatus,activeRadio:[9,8],connectionEpoch:1,page:'subghz',
  link:{connected:true,command:async(...args)=>{commands.push(args);return Uint8Array.of(1,7,1,0,0);}},
  $:()=>statusLabel,stopRadio:async()=>{stops++;context.activeRadio=null;},radioResult:text=>messages.push(text)});
 const implementation=source.slice(source.indexOf('async function readAnalyzerStatus(){'),source.indexOf('function bindSubGHzHold(){'));
 vm.runInContext(implementation,context);await context.readAnalyzerStatus();
 assert.deepEqual(commands,[[9,operation('SPECTRUM_STATUS')]]);
 assert.equal(stops,1);assert.match(statusLabel.textContent,/0x107/);assert.equal(messages[0],statusLabel.textContent);
 context.activeRadio=[9,3];await context.readAnalyzerStatus();assert.equal(commands.length,1);
});
