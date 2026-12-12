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
import {parseTag,parseAntennaStatus} from '../src/rf_tags.mjs';
import {encodeTagRecord,parseTagLibrary,encodeTagID} from '../src/rfid_library.mjs';
const card={name:'Tag',proto:'EM4100',uid:'00 00 01 02 03',bits:'64-bit  |  parity OK'};
test('RFID library round trips fixed native fields and stable IDs',()=>{
 const data=new Uint8Array(97);data[0]=1;data.set(encodeTagID(0xabcdef01),1);data.set(encodeTagRecord(card),5);
 assert.deepEqual(parseTagLibrary(data),[{id:0xabcdef01,...card}]);
 assert.deepEqual(parseTagLibrary(Uint8Array.of(0)),[]);
 assert.equal(encodeTagRecord(card).length,92);
});
test('RFID library rejects truncated, duplicate and malformed records',()=>{
 for(const bytes of [[],[17],[1],[0,0]])assert.throws(()=>parseTagLibrary(Uint8Array.from(bytes)));
 const data=new Uint8Array(193);data[0]=2;data.set(encodeTagID(7),1);data.set(encodeTagRecord(card),5);data.set(data.slice(1,97),97);
 assert.throws(()=>parseTagLibrary(data),/ID/);
 const single=data.slice(0,97);single[0]=1;single.fill(65,5,29);assert.throws(()=>parseTagLibrary(single),/text/);
 for(const name of ['', 'a'.repeat(24), 'a\0b', 'é'.repeat(12)])assert.throws(()=>encodeTagRecord({...card,name}));
 for(const id of [0,-1,1.5,0x100000000,NaN])assert.throws(()=>encodeTagID(id));
});

test('actual RFID controls save captured metadata and delete stable IDs',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const start=source.indexOf("  if(page==='nfc'||page==='rfid'){");
 const code=source.slice(start,source.indexOf("  if($('#subghz-read'))",start));
 const node=()=>({children:[],value:'',insertAdjacentHTML(){},append(child){this.children.push(child);},replaceChildren(){this.children=[];}});
 const elements=new Map(),commands=[];
 const $=key=>{if(!elements.has(key))elements.set(key,node());return elements.get(key);};
 const library=new Uint8Array(97);library[0]=1;library.set(encodeTagID(39),1);library.set(encodeTagRecord(card),5);
 const context=vm.createContext({$,connectionEpoch:1,page:'rfid',Uint8Array,DataView,Number,Object,parseTag,parseAntennaStatus,encodeTagRecord,parseTagLibrary,encodeTagID,
  document:{querySelector:node,createElement:node},panel:()=>'',runInteractive:fn=>fn(),stopRadio:async()=>{},radioResult(){},notify(){},confirmAction:async()=>true,renderTag(){},
  link:{connected:true,command:async(cat,op,payload)=>{commands.push([cat,op,payload]);if(op===1)return Uint8Array.of(1,0,0,1,2,3,0,9,0);if(op===0x10)return library;if(op===0x11)return encodeTagID(39);return new Uint8Array();}}});
 vm.runInContext(code,context);
 $('#rfid-name').value='Captured';await $('#lf-read').onclick();
 assert.equal($('#rfid-save-read').disabled,false);
 await $('#rfid-save-read').onclick();
 assert.deepEqual(commands.map(c=>c.slice(0,2)),[[0x13,1],[0x13,0x11],[0x13,0x10]]);
 const record=new Uint8Array(97);record[0]=1;record.set(encodeTagID(39),1);record.set(commands[1][2],5);
 assert.equal(parseTagLibrary(record)[0].uid,'00 00 01 02 03');
 $('#rfid-library').children[0].onclick();await $('#tag-details').children.at(-1).onclick();
 assert.deepEqual(commands[3].slice(0,2),[0x13,0x12]);
 assert.deepEqual(commands[3][2],encodeTagID(39));
 assert.equal(commands[4][1],0x10);
});

for(const replacement of [null,{}])test(`RFID library ignores a reply after ${replacement?'replacement':'leaving'}`,async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const start=source.indexOf("      const library=$('#rfid-library');");
 const code=source.slice(start,source.indexOf('      const save=',start));
 let current={},resolve,calls=0;
 const ctx=vm.createContext({rfCurrent:()=>true,$:id=>{assert.equal(id,'#rfid-library');return current;},
  parseTagLibrary:()=>{throw Error('stale data parsed');},
  link:{command:()=>{calls++;return new Promise(done=>resolve=done);}}});
 vm.runInContext(code+';globalThis.load=loadLibrary;',ctx);
 const pending=ctx.load();current=replacement;resolve(Uint8Array.of(0));await pending;
 await ctx.load();assert.equal(calls,1);
});

test('antenna status ignores a reply for a replaced RF screen',async()=>{
 const source=readFileSync(new URL('../src/app.mjs',import.meta.url),'utf8');
 const start=source.indexOf("    const rfState=$('#rf-state'),");
 const code=source.slice(start,source.indexOf('    if(category===0x13){',start));
 const previous={},replacement={};let current=previous,resolve;
 const ctx=vm.createContext({category:0x13,connectionEpoch:1,page:'rfid',$:()=>current,
  parseAntennaStatus:()=>{throw Error('stale response parsed');},
  link:{connected:true,command:()=>new Promise(done=>resolve=done)}});
 vm.runInContext(code+';globalThis.read=status;',ctx);
 const pending=ctx.read();current=replacement;resolve(new Uint8Array());await pending;
 assert.deepEqual(previous,{});assert.deepEqual(replacement,{});
});
