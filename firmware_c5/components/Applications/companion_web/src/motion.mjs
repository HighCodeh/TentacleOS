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

const POLL_MS=200;
export function parseMotion(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==124||[0,1,2,3,4,5].some(i=>bytes[i]>1)||bytes[6]||bytes[7])throw Error('Invalid Motion snapshot.');
 const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const vector=(offset,count)=>Array.from({length:count},(_,i)=>{const n=v.getFloat32(offset+i*4,true);if(!Number.isFinite(n))throw Error('Invalid sensor value.');return n;});
 const state={pending:!!bytes[0],cancelled:!!bytes[1],running:!!bytes[2],calibrated:!!bytes[3],zeroing:!!bytes[4],cleanup:!!bytes[5],error:v.getInt32(8,true),samples:v.getUint32(12,true),errors:v.getUint32(16,true),gaps:v.getUint32(20,true),zeroCount:v.getUint32(24,true),age:v.getUint32(28,true),matrix:vector(32,9),angles:vector(68,3),accel:vector(80,3),gyro:vector(92,3),bias:vector(104,3),temperature:vector(116,1)[0],rate:vector(120,1)[0]};
 if(state.matrix.some(n=>Math.abs(n)>1.01)||state.rate<0||state.zeroCount>160)throw Error('Invalid Motion orientation.');
 return state;
}
export async function showMotion(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Motion / IMU</h2><p>QMI8658A · relative orientation</p></div></div><div class="motion-stage"><div class="motion-device" data-device><span class="motion-front">HIGH BOY<br>↑</span><span class="motion-back">BACK</span><span class="motion-left"></span><span class="motion-right"></span><span class="motion-top"></span><span class="motion-bottom"></span></div></div><dl class="details"><div><dt>Angles °</dt><dd data-angles>—</dd></div><div><dt>Acceleration g</dt><dd data-accel>—</dd></div><div><dt>Gyroscope °/s</dt><dd data-gyro>—</dd></div><div><dt>Gyro bias °/s</dt><dd data-bias>—</dd></div><div><dt>Sensor die</dt><dd data-temperature>—</dd></div><div><dt>Sampling</dt><dd data-rate>—</dd></div><div><dt>Errors / gaps</dt><dd data-errors>—</dd></div></dl><progress data-calibration max="160" value="0"></progress><p data-status role="status">Press Start to read the Highboy motion sensor.</p><p class="hint">Keep the Highboy still during calibration. Yaw is relative and can drift. Temperature is the sensor die, not the battery.</p><div class="dialog-actions"><button data-start>Start</button><button data-center disabled>Recenter</button><button data-zero disabled>Calibrate</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);
 const render=state=>{
  $('[data-calibration]').value=state.zeroing?state.zeroCount:state.calibrated?160:0;
  $('[data-center]').disabled=$('[data-zero]').disabled=!state.running||state.cleanup||stopRequested;
  $('[data-errors]').textContent=state.errors+' / '+state.gaps;
  if(!state.samples)return;
  for(const key of ['angles','accel','gyro','bias'])$('[data-'+key+']').textContent=state[key].map(n=>n.toFixed(key==='accel'?3:2)).join(' / ');
  $('[data-temperature]').textContent=state.temperature.toFixed(1)+' °C';$('[data-rate]').textContent=state.rate.toFixed(1)+' Hz · '+state.samples+' samples';
  const m=state.matrix;$('[data-device]').style.transform='matrix3d('+[m[0],m[3],m[6],0,m[1],m[4],m[7],0,m[2],m[5],m[8],0,0,0,0,1].join(',')+')';
 };
 let control=null,running=false,needsStop=false,stopRequested=false,closeWanted=false,closed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(closed)return;$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const disconnected=()=>{closed=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!running)finish();},{once:true});
 const perform=async start=>{
  if(running||closed)return;running=true;$('[data-start]').disabled=true;$('[data-stop]').disabled=false;
  try{
   let ticket;
   if(start){needsStop=true;stopRequested=false;closeWanted=false;message('Starting motion sensor…');control=null;for(const key of ['angles','accel','gyro','bias','temperature','rate'])$('[data-'+key+']').textContent='—';
    ticket=await link.command(0,0x7f,new Uint8Array());if(closed)return;
    if(ticket.length!==4||!new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true))throw Error('Invalid capture ticket.');
   }else stopRequested=true;
   for(;;){
    if(closed)return;
    let op=stopRequested?0x81:0x80,payload=stopRequested?new Uint8Array():ticket;
    if(!stopRequested&&control!==null){op=0x82;payload=new Uint8Array(5);payload.set(ticket);payload[4]=control;control=null;}
    const bytes=await link.command(0,op,payload);if(closed)return;
    const state=parseMotion(bytes);render(state);
    if(!state.pending){needsStop=false;message(state.error?'Motion stopped (0x'+(state.error>>>0).toString(16)+').':'Motion stopped.',!!state.error);break;}
    const error=state.error?' · 0x'+(state.error>>>0).toString(16):'';
    message(state.cleanup?'Releasing sensor…'+error:stopRequested?'Stopping sensor…':state.error?'Sensor recovery'+error:!state.samples?'Sensor warming up…':state.age>1000?'No fresh data · '+state.age+' ms':state.zeroing?'Hold still · '+state.zeroCount+' / 160':'Live · relative orientation',!!state.error);
    await wait(POLL_MS);
   }
  }catch(error){message(error.message+' · Use Stop to retry cleanup.',true);}
  finally{running=false;if(closed){finish();return;}if(closeWanted&&!needsStop){dialog.close();return;}$('[data-center]').disabled=$('[data-zero]').disabled=true;$('[data-start]').disabled=needsStop;$('[data-stop]').disabled=!needsStop;$('[data-stop]').textContent=needsStop?'Retry cleanup':'Stop';}
 };
 $('[data-center]').onclick=()=>{control=0;};
 $('[data-zero]').onclick=()=>{control=1;};
 $('[data-start]').onclick=()=>perform(true);
 $('[data-stop]').onclick=()=>{stopRequested=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!running&&!needsStop){dialog.close();return;}stopRequested=true;message('Stopping before closing…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();await done;
}
