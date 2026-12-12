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
import {parseSpectrum,waterfallColor,SpectrumView} from '../src/spectrum.mjs';
test('spectrum decodes signed dBm and reports peak on the measured frequency grid',()=>{
 const data=new Uint8Array(97),view=new DataView(data.buffer);view.setUint32(0,433920000,true);view.setUint32(4,2000000,true);view.setUint32(8,432920000,true);view.setUint32(12,25000,true);data[16]=80;data.fill(156,17);data[17+24]=226;
 const line=parseSpectrum(data);assert.equal(line.peak,24);assert.equal(line.values[24],-30);assert.equal(line.peakFrequency,433520000);
 for(let i=0;i<97;i++)assert.throws(()=>parseSpectrum(data.slice(0,i)));
 view.setUint32(12,0,true);assert.throws(()=>parseSpectrum(data));
});
test('waterfall palette covers cold, warm and saturated signals with bounded channels',()=>{
 assert.deepEqual(waterfallColor(-200),[0,0,20]);assert.deepEqual(waterfallColor(0),[255,255,255]);
 assert.notDeepEqual(waterfallColor(-90),waterfallColor(-50));
 for(let dbm=-128;dbm<0;dbm++)for(const value of waterfallColor(dbm))assert.ok(Number.isInteger(value)&&value>=0&&value<=255);
});

test('appearance redraw preserves paused sweep history and ignores retired canvases',()=>{
 const previous=globalThis.getComputedStyle;
 let color='dark',strokes=[],writes=0,clears=0;
 globalThis.getComputedStyle=()=>({color,getPropertyValue:()=>color});
 const context={clearRect(){clears++;},beginPath(){},moveTo(){},lineTo(){},stroke(){strokes.push(this.strokeStyle);},fillText(){}};
 const waterfallContext={clearRect(){},drawImage(){},createImageData(){return {data:new Uint8ClampedArray(320)};},putImageData(){writes++;}};
 const trace={isConnected:true,getContext:()=>context},waterfall={getContext:()=>waterfallContext},status={};
 try{
  const renderer=new SpectrumView(trace,waterfall,status);
  renderer.redraw();assert.equal(writes,0);
  const data=new Uint8Array(97),view=new DataView(data.buffer);
  view.setUint32(0,433920000,true);view.setUint32(4,2000000,true);view.setUint32(8,432920000,true);view.setUint32(12,25000,true);data[16]=80;data.fill(156,17);
  renderer.accept(data);const text=status.textContent;assert.equal(writes,1);assert.equal(renderer.sweeps,1);
  color='light';strokes=[];renderer.redraw();assert.ok(strokes.length);assert.ok(strokes.every(value=>value==='light'));
  assert.equal(status.textContent,text);assert.equal(writes,1);assert.equal(renderer.sweeps,1);
  trace.isConnected=false;const before=clears;renderer.redraw();assert.equal(clears,before);
  trace.isConnected=true;renderer.reset();const after=clears;renderer.redraw();assert.equal(clears,after);assert.equal(renderer.lastLine,null);
 }finally{if(previous===undefined)delete globalThis.getComputedStyle;else globalThis.getComputedStyle=previous;}
});
