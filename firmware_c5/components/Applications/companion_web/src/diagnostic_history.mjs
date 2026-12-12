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

const SAMPLE_LIMIT=60;
const SVG_NS='http://www.w3.org/2000/svg';
export class DiagnosticHistory {
 constructor(){this.samples=[];}
 add(data){
  if(!Number.isFinite(data.uptime)||!Number.isFinite(data.internalFree)||!Number.isFinite(data.dmaFree)||data.internalFree<0||data.dmaFree<0)throw Error('Invalid memory sample.');
  if(this.samples.length&&data.uptime<this.samples.at(-1).uptime)this.samples=[];
  const sample={uptime:data.uptime,internalFree:data.internalFree,dmaFree:data.dmaFree};
  if(this.samples.at(-1)?.uptime===data.uptime)this.samples[this.samples.length-1]=sample;
  else this.samples.push(sample);
  if(this.samples.length>SAMPLE_LIMIT)this.samples.shift();
 }
 render(container){
  if(!container)return;
  container.replaceChildren();
  if(!this.samples.length)return;
  const top=Math.max(1024,...this.samples.flatMap(sample=>[sample.internalFree,sample.dmaFree]));
  const svg=document.createElementNS(SVG_NS,'svg');svg.setAttribute('viewBox','0 0 600 160');svg.setAttribute('role','img');svg.setAttribute('aria-label','Internal and DMA-capable free memory history');
  const first=this.samples[0].uptime,last=this.samples.at(-1).uptime;
  for(const field of ['internalFree','dmaFree']){
   const line=document.createElementNS(SVG_NS,'polyline');
   line.setAttribute('points',this.samples.map(sample=>`${10+580*(sample.uptime-first)/Math.max(1,last-first)},${150-140*sample[field]/top}`).join(' '));
   const style=field==='internalFree'?'memory-internal':'memory-dma';
   line.setAttribute('class',style);svg.append(line);
   const marker=document.createElementNS(SVG_NS,'circle');marker.setAttribute('cx',this.samples.length===1?'10':'590');marker.setAttribute('cy',String(150-140*this.samples.at(-1)[field]/top));marker.setAttribute('r','3');marker.setAttribute('class',style);svg.append(marker);
  }
  const label=document.createElement('p');label.className='muted';label.textContent=`${this.samples.length} samples · ${last-first}s · scale 0–${(top/1024).toFixed(1)} KiB. Internal: solid; DMA-capable: dashed (overlaps internal memory).`;
  container.append(svg,label);
 }
}
