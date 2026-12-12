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


export const spectrumCommands=Object.freeze({category:9,start:6,line:7,stop:8,status:0x12});
export function parseSpectrumStatus(data){
 if(data.length!==5||data[0]>1)throw new Error('Invalid analyzer status.');
 return {polling:!!data[0],error:new DataView(data.buffer,data.byteOffset,data.byteLength).getInt32(1,true)};
}
const BINS=80,ROWS=160;
export function parseSpectrum(data){
  if(data.length!==17+BINS||data[16]!==BINS)throw new Error('Invalid spectrum sweep.');
  const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
  const center=view.getUint32(0,true),span=view.getUint32(4,true),start=view.getUint32(8,true),step=view.getUint32(12,true);
  if(!span||!step||start<300000000||start+(BINS-1)*step>928000000)throw new Error('Invalid spectrum range.');
  const values=Array.from({length:BINS},(_,i)=>view.getInt8(17+i));
  let peak=0;for(let i=1;i<BINS;i++)if(values[i]>values[peak])peak=i;
  return {center,span,start,step,values,peak,peakFrequency:start+peak*step};
}
export function waterfallColor(dbm,floor=-110,ceiling=-30){
 const stops=[[0,0,20],[0,40,180],[0,210,240],[70,230,80],[255,220,0],[255,60,0],[255,255,255]];
 const position=Math.max(0,Math.min(1,(dbm-floor)/(ceiling-floor)))*(stops.length-1),index=Math.min(stops.length-2,Math.floor(position)),fraction=position-index;
 return stops[index].map((value,channel)=>Math.round(value+(stops[index+1][channel]-value)*fraction));
}
export class SpectrumView{
 constructor(trace,waterfall,status){this.trace=trace;this.waterfall=waterfall;this.status=status;this.sweeps=0;trace.width=640;trace.height=200;waterfall.width=BINS;waterfall.height=ROWS;this.reset();}
 reset(){this.lastLine=null;this.sweeps=0;this.lastRange='';this.waterfall.getContext('2d').clearRect(0,0,BINS,ROWS);this.trace.getContext('2d').clearRect(0,0,640,200);this.status.textContent='Waiting for a complete sweep…';}
 accept(data){
  const line=parseSpectrum(data),range=`${line.start}/${line.step}`;if(this.lastRange!==range)this.reset();this.lastRange=range;
  this.lastLine=line;this.redraw();
  const floor=-110,ceiling=-30;
  const wf=this.waterfall.getContext('2d');wf.drawImage(this.waterfall,0,0,BINS,ROWS-1,0,1,BINS,ROWS-1);const row=wf.createImageData(BINS,1);
  line.values.forEach((value,i)=>{row.data.set(waterfallColor(value,floor,ceiling),i*4);row.data[i*4+3]=255;});wf.putImageData(row,0,0);
  this.status.textContent=`Peak ${(line.peakFrequency/1e6).toFixed(3)} MHz / ${line.values[line.peak]} dBm · ${++this.sweeps} sweeps · ${Math.round(line.step/1000)} kHz per bin`;
 }
 redraw(){
  if(!this.lastLine||!this.trace.isConnected)return;
  const line=this.lastLine;
  const floor=-110,ceiling=-30,ctx=this.trace.getContext('2d'),style=getComputedStyle(this.trace);
  ctx.clearRect(0,0,640,200);ctx.strokeStyle=style.getPropertyValue('--line').trim()||'#343448';ctx.fillStyle=style.color;ctx.font='11px sans-serif';
  for(let dbm=floor;dbm<=ceiling;dbm+=20){const y=12+(ceiling-dbm)/(ceiling-floor)*164;ctx.beginPath();ctx.moveTo(34,y);ctx.lineTo(630,y);ctx.stroke();ctx.fillText(String(dbm),1,y+4);}
  ctx.strokeStyle=style.getPropertyValue('--accent').trim()||'#a981ff';ctx.lineWidth=2;ctx.beginPath();
  line.values.forEach((value,i)=>{const x=34+i/(BINS-1)*596,y=12+(ceiling-Math.max(floor,Math.min(ceiling,value)))/(ceiling-floor)*164;if(i)ctx.lineTo(x,y);else ctx.moveTo(x,y);});ctx.stroke();
  ctx.fillText(`${(line.start/1e6).toFixed(3)} MHz`,34,196);ctx.textAlign='right';ctx.fillText(`${((line.start+(BINS-1)*line.step)/1e6).toFixed(3)} MHz`,630,196);ctx.textAlign='left';
 }

}
