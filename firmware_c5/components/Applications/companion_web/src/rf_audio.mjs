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

const POLL_MS=250, STATUS_BYTES=96, MAX_SAMPLES=64000;
const phases=['Ready','Waiting for sender','Receiving audio','Playing audio','Finished','Reception failed','Releasing radio'];
const errorText=value=>'0x'+(value>>>0).toString(16).padStart(4,'0');
export function parseRfAudio(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==STATUS_BYTES||[0,1,3,4].some(i=>bytes[i]>1)||bytes[2]>=phases.length||[5,93,94,95].some(i=>bytes[i]!==0))throw Error('Invalid RF Audio status.');
 const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),name=bytes.subarray(60,93),end=name.indexOf(0);
 if(end<0)throw Error('Invalid RF Audio name.');
 const counters=Array.from({length:11},(_,i)=>view.getUint32(16+4*i,true));
 const [received,total,packets,badCRC,duplicates,rejected,crc,session,played,missing,latency]=counters;
 if(total>MAX_SAMPLES||received>total||played>total)throw Error('Invalid RF Audio progress.');
 return {pending:!!bytes[0],cancelled:!!bytes[1],phase:bytes[2],live:!!bytes[3],integrity:!!bytes[4],rssi:view.getInt16(6,true)/2,error:view.getInt32(8,true),cleanup:view.getInt32(12,true),received,total,packets,badCRC,duplicates,rejected,crc,session,played,missing,latency,name:new TextDecoder().decode(name.subarray(0,end))};
}
export async function showRfAudio(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>RF Audio</h2><p>433.92 MHz · digital audio link · Highboy speaker</p></div></div><label>Reception mode<select data-mode><option value="1">FAST · play while receiving</option><option value="0">VERIFIED · check entire clip before playback</option></select></label><p class="notice">Use a compatible RF Audio sender in the same mode. This receives digital clips, not FM broadcast audio. Maximum 8 seconds at 8 kHz mono.</p><h3 data-name>Waiting for a clip</h3><label>Received <output data-received>—</output><progress data-rx max="100" value="0"></progress></label><label>Played <output data-played>—</output><progress data-play max="100" value="0"></progress></label><dl class="details" data-fields></dl><p data-status role="status">Press Listen to start the receiver.</p><p class="hint">FAST replaces missing samples with silence; only VERIFIED requires the complete file CRC before playing. Closing stops reception and playback.</p><div class="dialog-actions"><button data-start>Listen</button><button data-stop disabled>Stop</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);$('[data-mode]').value='1';
 let running=false,needsStop=false,stopRequested=false,closeWanted=false,closed=false,finish;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(closed)return;$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const display=state=>{
  $('[data-name]').textContent=state.name||'Waiting for a clip';
  $('[data-received]').textContent=`${state.received} / ${state.total} bytes`;
  $('[data-played]').textContent=`${state.played} / ${state.total} samples`;
  $('[data-rx]').value=state.total?100*state.received/state.total:0;
  $('[data-play]').value=state.total?100*state.played/state.total:0;
  const rows=[['Mode',state.live?'FAST':'VERIFIED'],['File CRC',state.integrity?'Verified':state.total?'Not verified':'—'],['Signal',state.packets?state.rssi+' dBm':'—'],['Packets',state.packets],['Damaged packets',state.badCRC],['Duplicates',state.duplicates],['Rejected packets',state.rejected],['Missing samples',state.missing],['Startup latency',state.latency?state.latency+' ms':'—'],['Sender session',state.session?errorText(state.session):'—'],['File CRC32',state.total?errorText(state.crc):'—']];
  $('[data-fields]').replaceChildren();for(const [label,value] of rows){const row=document.createElement('div'),term=document.createElement('dt'),detail=document.createElement('dd');term.textContent=label;detail.textContent=String(value);row.append(term,detail);$('[data-fields]').append(row);}
 };
 const disconnected=()=>{closed=true;dialog.close();};link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();if(!running)finish();},{once:true});
 const perform=async start=>{
  if(running||closed)return;running=true;$('[data-start]').disabled=true;$('[data-mode]').disabled=true;$('[data-stop]').disabled=false;
  try{
   let ticket;
   if(start){const mode=Number($('[data-mode]').value);if(![0,1].includes(mode))throw Error('Choose FAST or VERIFIED.');needsStop=true;stopRequested=false;closeWanted=false;message('Starting RF Audio…');$('[data-fields]').replaceChildren();$('[data-name]').textContent='Waiting for a clip';$('[data-received]').textContent=$('[data-played]').textContent='—';$('[data-rx]').value=$('[data-play]').value=0;
    ticket=await link.command(9,0x15,Uint8Array.of(mode));if(closed)return;
    if(ticket.length!==4||!new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true))throw Error('Invalid RF Audio ticket.');
   }else stopRequested=true;
   for(;;){
    if(closed)return;
    const bytes=await link.command(9,stopRequested?0x17:0x16,stopRequested?new Uint8Array():ticket);if(closed)return;
    const state=parseRfAudio(bytes);display(state);
    const errors=[state.error?'Operation '+errorText(state.error):'',state.cleanup?'Cleanup '+errorText(state.cleanup):''].filter(Boolean).join(' · ');
    if(!state.pending){needsStop=false;message(errors|| (state.cancelled?'Stopped.':phases[state.phase]),!!errors);break;}
    message((stopRequested?'Stopping…':phases[state.phase])+(errors?' · '+errors:''),!!errors);
    await wait(POLL_MS);
   }
  }catch(error){message(error.message+(needsStop?' · Use Stop to retry cleanup.':''),true);}
  finally{running=false;if(closed){finish();return;}if(closeWanted&&!needsStop){dialog.close();return;}$('[data-start]').disabled=needsStop;$('[data-mode]').disabled=needsStop;$('[data-stop]').disabled=!needsStop;$('[data-stop]').textContent=needsStop?'Retry cleanup':'Stop';}
 };
 $('[data-start]').onclick=()=>perform(true);
 $('[data-stop]').onclick=()=>{stopRequested=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!running&&!needsStop){dialog.close();return;}stopRequested=true;message('Stopping before closing…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();await done;
}
