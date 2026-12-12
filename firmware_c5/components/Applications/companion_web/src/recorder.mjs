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

import {confirmAction} from './confirmation.mjs';
const STATUS_BYTES=112, RATE=16000, MAX_SAMPLES=80000, POLL_MS=250;
const phases=['Ready','Preparing recorder','Recording microphone','Playing recording','Saving WAV','Stopping','Session ended'];
const code=value=>'0x'+(value>>>0).toString(16).padStart(4,'0');
export function parseRecorder(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==STATUS_BYTES||[0,1,3].some(i=>bytes[i]>1)||bytes[2]>=phases.length||bytes.subarray(108).some(value=>value!==0))throw Error('Invalid recorder status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),samples=view.getUint32(8,true),position=view.getUint32(12,true),peak=view.getInt32(20,true),rms=view.getInt32(24,true);
 if(samples>MAX_SAMPLES||position>samples||peak<0||peak>32768||rms<0||rms>32768)throw Error('Invalid recorder levels or progress.');
 const pathBytes=bytes.subarray(28,108),end=pathBytes.indexOf(0);
 if(end<0||pathBytes.subarray(end).some(value=>value!==0))throw Error('Invalid recording path.');
 const path=new TextDecoder('utf-8',{fatal:true}).decode(pathBytes.subarray(0,end));
 if(path&&!/^\/sdcard\/recordings\/rec_[0-9]{3}\.wav$/.test(path))throw Error('Invalid recording path.');
 return {active:!!bytes[0],busy:!!bytes[1],phase:bytes[2],loop:!!bytes[3],error:view.getInt32(4,true),samples,position,repeats:view.getUint32(16,true),peak,rms,path};
}
export async function showRecorder(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Microphone recorder</h2><p>Highboy microphone · 16 kHz mono · up to 5 seconds</p></div></div><div class="form-grid"><label>Recording level<select data-level><option value="1">1 · Low</option><option value="2">2</option><option value="3">3 · Normal</option><option value="4">4</option><option value="5">5 · High</option></select></label><label class="check"><input data-loop type="checkbox"> Loop speaker playback</label></div><p class="hint">Level normalizes the recording after capture. Highboy retains the clip until this dialog closes; save it to keep a WAV on microSD.</p><label>Microphone peak <output data-peak>—</output><progress data-meter max="32768" value="0"></progress></label><label>Recording <output data-duration>No recording</output><progress data-progress max="100" value="0"></progress></label><dl class="details"><div><dt>Playback</dt><dd data-playback>—</dd></div><div><dt>Microphone RMS</dt><dd data-rms>—</dd></div><div><dt>Saved file</dt><dd data-path>Not saved</dd></div></dl><p data-status role="status">Preparing recorder…</p><div class="dialog-actions"><button class="primary" data-record disabled>Record</button><button data-play disabled>Play</button><button data-save disabled>Save WAV</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-level]').value='3';
 let ticket=null,state=null,running=false,closed=false,closing=false,needsClose=false,failed=false,queued=null,mutating=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(closed)return;$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const controls=()=>{
  if(closed)return;const busy=!state?.active||state.busy||queued!==null||mutating||closing||failed;
  $('[data-record]').disabled=busy;$('[data-level]').disabled=busy;$('[data-loop]').disabled=busy;
  $('[data-play]').disabled=busy||!state?.samples;$('[data-save]').disabled=busy||!state?.samples;
  $('[data-stop]').disabled=failed?running:closing||(!state?.busy&&!queued&&!mutating);$('[data-stop]').textContent=failed?'Retry cleanup':'Stop';
 };
 const display=value=>{
  state=value;$('[data-duration]').textContent=value.samples?`${(value.samples/RATE).toFixed(2)} s · ${value.samples.toLocaleString()} samples`:'No recording';
  $('[data-peak]').textContent=value.peak?`${(20*Math.log10(value.peak/32768)).toFixed(1)} dBFS`:'—';
  $('[data-rms]').textContent=value.rms?`${(20*Math.log10(value.rms/32768)).toFixed(1)} dBFS`:'—';$('[data-meter]').value=value.peak;
  if(value.busy&&value.phase===2)$('[data-progress]').removeAttribute('value');else $('[data-progress]').value=value.phase===3&&value.samples?100*value.position/value.samples:value.samples?100:0;
  $('[data-playback]').textContent=value.position||value.repeats?`${(value.position/RATE).toFixed(2)} s queued · ${value.repeats} completed passes`:'—';
  $('[data-path]').textContent=value.path||'Not saved';
  message(phases[value.phase]+(value.error?' · '+code(value.error):value.path?' · Saved to microSD':''),!!value.error);controls();
 };
 const disconnect=()=>{closed=true;dialog.close();};link.addEventListener?.('disconnected',disconnect);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnect);dialog.remove();if(!running)finish();},{once:true});
 const pump=async()=>{
  if(running||closed)return;running=true;
  try{
   if(!ticket&&!closing){needsClose=true;const opened=await link.command(10,0x28);if(closed)return;if(!(opened instanceof Uint8Array)||opened.length!==4||!new DataView(opened.buffer,opened.byteOffset,4).getUint32(0,true))throw Error('Invalid recorder ticket.');ticket=opened;}
   while(!closed){
    const action=closing?{op:0x2e}:queued||{op:0x2d};queued=null;mutating=![0x2d,0x2e].includes(action.op);controls();
    const payload=action.op===0x2e&&!ticket?new Uint8Array():action.option===undefined?ticket:Uint8Array.of(...ticket,action.option);
    const bytes=await link.command(10,action.op,payload);if(closed)return;mutating=false;display(parseRecorder(bytes));
    if(!state.active){needsClose=false;if(closing)dialog.close();break;}
    await wait(POLL_MS);
   }
  }catch(error){failed=true;message(error.message+' · Close or Retry cleanup before starting another operation.',true);}
  finally{running=false;mutating=false;if(closed)finish();else controls();}
 };
 const enqueue=(op,option)=>{if(closed||closing||failed||!state?.active||state.busy||queued||mutating)return;queued={op,option};controls();};
 $('[data-record]').onclick=async()=>{const level=Number($('[data-level]').value);if(!Number.isInteger(level)||level<1||level>5){message('Choose a recording level from 1 to 5.',true);return;}if(state?.samples){const original=ticket,samples=state.samples,path=state.path;if(!await confirmAction(link,{title:'Replace recording?',message:path?'Replace the current recording? The saved WAV will remain on microSD.':'Replace the current unsaved recording?',accept:'Record again'}))return;if(ticket!==original||state?.samples!==samples||state?.path!==path)return;}enqueue(0x29,level);};
 $('[data-play]').onclick=()=>enqueue(0x2a,$('[data-loop]').checked?1:0);
 $('[data-save]').onclick=()=>enqueue(0x2b);
 const close=()=>{if(closed)return;closing=true;queued=null;if(!needsClose){dialog.close();return;}message('Releasing microphone, speaker and recording…');controls();if(!running)return pump();};
 $('[data-stop]').onclick=()=>{if(failed)return close();queued={op:0x2c};controls();};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();void pump();await done;
}
