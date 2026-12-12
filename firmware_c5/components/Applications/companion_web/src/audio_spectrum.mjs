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

const POLL_MS=250;
const BAND_COUNT=24;
export function parseAudioSpectrum(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==62||[0,1,12,13].some(i=>bytes[i]>1))throw Error('Invalid audio spectrum response.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
 const state={pending:!!bytes[0],cancelled:!!bytes[1],error:view.getInt32(2,true),sequence:view.getUint32(6,true),peak:view.getInt16(10,true)/100,clipped:!!bytes[12],cleanup:!!bytes[13],bands:[]};
 if(state.peak < -60||state.peak>0)throw Error('Invalid microphone level.');
 for(let i=0;i<BAND_COUNT;i++){const value=view.getUint16(14+2*i,true);if(value>1000)throw Error('Invalid audio band.');state.bands.push(value/1000);}
 return state;
}
export async function showAudioSpectrum(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Audio spectrum</h2><p>Highboy microphone · 16 kHz · 24 bands</p></div></div><div class="audio-spectrum-bars" data-bars aria-label="Relative microphone spectrum"></div><div class="audio-spectrum-axis"><span>63 Hz</span><span>250 Hz</span><span>1 kHz</span><span>6.25 kHz</span></div><dl class="details"><div><dt>Peak</dt><dd data-peak>—</dd></div><div><dt>Clipping</dt><dd data-clip>—</dd></div></dl><p data-status role="status">Press Start to use the Highboy microphone.</p><p class="hint">Adaptive levels, not calibrated sound pressure. No recording is saved. Closing stops capture; loss of connection expires the capture lease.</p><div class="dialog-actions"><button data-start>Start</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector),bars=[];
 for(let i=0;i<BAND_COUNT;i++){const bar=document.createElement('span');bar.style.height='0%';$('[data-bars]').append(bar);bars.push(bar);}
 let running=false,needsStop=false,stopRequested=false,closeWanted=false,closed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(closed)return;$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const disconnected=()=>{closed=true;dialog.close();};
 link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!running)finish();},{once:true});
 const perform=async start=>{
  if(running||closed)return;running=true;$('[data-start]').disabled=true;$('[data-stop]').disabled=false;
  try{
   let ticket;
   if(start){needsStop=true;stopRequested=false;closeWanted=false;message('Starting microphone…');bars.forEach(bar=>bar.style.height='0%');$('[data-peak]').textContent=$('[data-clip]').textContent='—';
    ticket=await link.command(10,0x24,new Uint8Array());if(closed)return;
    if(ticket.length!==4||!new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true))throw Error('Invalid capture ticket.');
   }else stopRequested=true;
   for(;;){
    if(closed)return;
    const bytes=await link.command(10,stopRequested?0x26:0x25,stopRequested?new Uint8Array():ticket);if(closed)return;
    const state=parseAudioSpectrum(bytes);
    if(state.sequence){bars.forEach((bar,i)=>bar.style.height=(state.bands[i]*100)+'%');$('[data-peak]').textContent=state.peak.toFixed(1)+' dBFS';$('[data-clip]').textContent=state.clipped?'Clipping':'Clear';}
    if(!state.pending){needsStop=false;message(state.error?'Capture stopped (0x'+(state.error>>>0).toString(16)+').':'Microphone stopped.',!!state.error);break;}
    message(state.cleanup?'Releasing microphone…':stopRequested?'Stopping capture…':state.sequence?'Listening · frame '+state.sequence:'Waiting for microphone samples…');
    await wait(POLL_MS);
   }
  }catch(error){message(error.message+' · Use Stop to retry cleanup.',true);}
  finally{running=false;if(closed){finish();return;}if(closeWanted&&!needsStop){dialog.close();return;}$('[data-start]').disabled=needsStop;$('[data-stop]').disabled=!needsStop;$('[data-stop]').textContent=needsStop?'Retry cleanup':'Stop';}
 };
 $('[data-start]').onclick=()=>perform(true);
 $('[data-stop]').onclick=()=>{stopRequested=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!running&&!needsStop){dialog.close();return;}stopRequested=true;message('Stopping before closing…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();await done;
}
