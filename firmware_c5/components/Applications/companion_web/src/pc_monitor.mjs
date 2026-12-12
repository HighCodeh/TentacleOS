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

const SAMPLE_BYTES=180, INTERVAL_MS=1000, TIMEOUT_MS=5000;
export function parsePcSample(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==SAMPLE_BYTES||bytes[0]!==1||bytes[1])throw Error('Invalid PC telemetry sample.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const cpu=view.getUint16(2,true)/100,ram=view.getUint16(4,true)/100,disk=view.getUint16(6,true)/100;
 const ramUsed=view.getUint32(8,true),ramTotal=view.getUint32(12,true),diskUsed=view.getUint32(16,true),diskTotal=view.getUint32(20,true);
 if([cpu,ram,disk].some(value=>value>100)||!ramTotal||!diskTotal||ramUsed>ramTotal||diskUsed>diskTotal)throw Error('Invalid PC usage counters.');
 const text=(offset,size)=>{const field=bytes.subarray(offset,offset+size),end=field.indexOf(0);if(end<0||field.subarray(end).some(value=>value!==0)||field.subarray(0,end).some(value=>value<32||value>126))throw Error('Invalid PC telemetry text.');return new TextDecoder().decode(field.subarray(0,end));};
 const hostname=text(24,32),volume=text(56,32),localIp=text(88,46),publicIp=text(134,46);
 if(!hostname||!volume)throw Error('Missing computer identity.');
 return {cpu,ram,disk,ramUsed,ramTotal,diskUsed,diskTotal,hostname,volume,localIp,publicIp};
}
export async function fetchPcSample(port,token,{fetcher=fetch,signal}={}){
 if(!Number.isInteger(port)||port<1||port>65535||!/^[-_A-Za-z0-9]{43}$/.test(token))throw Error('Enter the collector port and session token printed in the terminal.');
 const response=await fetcher(`http://127.0.0.1:${port}/sample`,{headers:{Authorization:'Bearer '+token},cache:'no-store',credentials:'omit',redirect:'error',signal});
 if(!response.ok)throw Error(`Collector rejected the request (${response.status}). Check its origin and token.`);
 if(!response.body)throw Error('Collector returned no sample.');
 const reader=response.body.getReader(),bytes=new Uint8Array(SAMPLE_BYTES);let size=0,complete=false;
 try{while(true){const chunk=await reader.read();if(chunk.done){complete=true;break;}if(chunk.value.length>SAMPLE_BYTES-size)throw Error('Collector sample is too large.');bytes.set(chunk.value,size);size+=chunk.value.length;}}
 finally{if(!complete)await reader.cancel();reader.releaseLock();}
 if(size!==SAMPLE_BYTES)throw Error('Collector sample is incomplete.');
 return {bytes,sample:parsePcSample(bytes)};
}
export async function showPcMonitor(link,{fetcher=fetch,wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<h2>PC Monitor</h2><p>CPU, memory and disk usage from this computer</p><p class="hint">Run tools/host_link/pc_monitor_web.py with --origin set to this Highboy page origin. The browser may ask for local-network access.</p><div class="form-grid"><label>Collector port<input data-port type="number" min="1" max="65535" value="8768"></label><label>Session token<input data-token type="password" autocomplete="off" spellcheck="false"></label></div><div class="form-grid">'+['cpu','ram','disk'].map(name=>`<label>${name.toUpperCase()} <output data-${name}>—</output><progress data-${name}-bar max="100" value="0"></progress></label>`).join('')+'</div><dl data-fields class="details"></dl><p data-status role="status">Start the local collector, then enter its token.</p><div class="dialog-actions"><button data-start class="primary">Start monitor</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-port]').value='8768';
 let running=false,stop=false,closing=false,closed=false,controller=null,finish;const done=new Promise(resolve=>finish=resolve);
 const message=(value,error=false)=>{if(closed)return;$('[data-status]').textContent=value;$('[data-status]').classList.toggle('error',error);};
 const clear=()=>{for(const key of ['cpu','ram','disk']){$(`[data-${key}]`).textContent='—';$(`[data-${key}-bar]`).value=0;}$('[data-fields]').replaceChildren();};
 const controls=()=>{if(closed)return;for(const key of ['port','token','start'])$(`[data-${key}]`).disabled=running||closing;$('[data-stop]').disabled=!running||stop;};
 const halt=()=>{stop=true;controller?.abort();clear();controls();};
 const close=()=>{closing=true;halt();if(!running)dialog.close();else message('Finishing the current telemetry request…');};
 const disconnect=()=>{closing=true;halt();dialog.close();};link.addEventListener?.('disconnected',disconnect);
 dialog.addEventListener('close',()=>{closed=true;closing=true;halt();$('[data-token]').value='';link.removeEventListener?.('disconnected',disconnect);dialog.remove();if(!running)finish();},{once:true});
 dialog.addEventListener('cancel',event=>{event.preventDefault();close();});$('[data-close]').onclick=close;$('[data-stop]').onclick=()=>{halt();message('Monitoring stopped.');};
 $('[data-start]').onclick=async()=>{
  if(running||closing)return;running=true;stop=false;clear();controls();const port=Number($('[data-port]').value),token=$('[data-token]').value;
  try{while(!stop&&!closed){
   if(!link.connected)throw Error('Connect Highboy before starting PC Monitor.');
   controller=new AbortController();const timer=setTimeout(()=>controller.abort(),TIMEOUT_MS);let result;
   try{result=await fetchPcSample(port,token,{fetcher,signal:controller.signal});}finally{clearTimeout(timer);controller=null;}
   if(stop||closed)break;
   await link.command(0,0x4e,result.bytes);if(stop||closed)break;
   const data=result.sample;for(const key of ['cpu','ram','disk']){$(`[data-${key}]`).textContent=data[key].toFixed(1)+'%';$(`[data-${key}-bar]`).value=data[key];}
   $('[data-fields]').replaceChildren();for(const [name,value] of [['Computer',data.hostname],['RAM',`${data.ramUsed} / ${data.ramTotal} MiB`],['Volume',data.volume],['Disk',`${data.diskUsed} / ${data.diskTotal} MiB`],['Local IP',data.localIp||'Unavailable'],['Public IP',data.publicIp||'Not collected']]){const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-fields]').append(row);}
   message('Live sample acknowledged by Highboy.');await wait(INTERVAL_MS);
  }}catch(error){if(!stop&&!closed){clear();message(error.name==='AbortError'?'Collector timed out. Check that it is running.':error.message,true);}}
  finally{running=false;controller=null;if(closing){if(!closed)dialog.close();else finish();}else controls();}
 };
 document.body.append(dialog);dialog.showModal();await done;
}
