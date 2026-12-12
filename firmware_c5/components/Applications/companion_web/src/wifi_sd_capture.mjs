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


import {parseWifiMonitor} from './wifi_monitor.mjs';

const POLL_MS=750;
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const STATES=['Idle','Starting capture','Recording to microSD','Closing capture','Capture saved','Capture failed'];
export function parseWifiSdCapture(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==273||bytes[4]>=STATES.length)throw Error('Invalid SD capture status.');
 const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),length=v.getBigUint64(9,true),end=bytes.indexOf(0,17);
 if(end<17||length>BigInt(Number.MAX_SAFE_INTEGER))throw Error('Invalid capture file metadata.');
 const path=new TextDecoder('utf-8',{fatal:true}).decode(bytes.subarray(17,end));
 if(path&&(!path.startsWith('/sdcard/')||path.includes('..')))throw Error('Invalid capture file path.');
 return {ticket:v.getUint32(0,true),state:bytes[4],error:v.getInt32(5,true),bytes:Number(length),path,pending:bytes[4]>0&&bytes[4]<4};
}
export function parseWifiObservationBssid(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length!==6||!bytes.some(Boolean)||(bytes[0]&1))throw Error('Invalid observed AP address.');
 return [...bytes].map(value=>value.toString(16).padStart(2,'0')).join(':').toUpperCase();
}
export function parseWifiCaptureDetails(bytes){
 if(!(bytes instanceof Uint8Array)||bytes.length<25||bytes[4]>8||bytes.length!==25+bytes[4]*75)throw Error('Invalid per-AP capture details.');
 const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength),files=[];
 for(let i=0;i<bytes[4];i++){
  const offset=25+i*75,end=bytes.indexOf(0,offset+11);
  if(bytes[offset+6]>1||end<offset+11||end>=offset+75)throw Error('Invalid capture filename.');
  const filename=new TextDecoder().decode(bytes.subarray(offset+11,end));
  if(!filename||filename.includes('/')||filename==='.'||filename==='..')throw Error('Invalid capture filename.');
  files.push({bssid:[...bytes.subarray(offset,offset+6)].map(b=>b.toString(16).padStart(2,'0')).join(':').toUpperCase(),hasSsid:!!bytes[offset+6],frames:v.getUint32(offset+7,true),filename});
 }
 return {ticket:v.getUint32(0,true),frames:v.getUint32(5,true),pending:v.getUint32(9,true),peak:v.getUint32(13,true),dropped:v.getUint32(17,true),discarded:v.getUint32(21,true),files};
}
export async function showWifiSdCapture(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog wifi-capture-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Capture to microSD</h2><p class="muted">Native PCAP writer · current channel</p></div></div><p class="notice">Passive capture on the current Wi-Fi channel. Saves directly to microSD; Stop finishes writing before closing.</p><label>Capture filter<select data-filter><option value="0">RAW · all frames</option><option value="1">Beacons</option><option value="2">Probe requests and responses</option><option value="3">EAPOL · handshake frames</option><option value="4">PMKID</option></select></label><p class="muted">EAPOL and PMKID files are grouped by access point.</p><dl class="details"><div><dt>Destination</dt><dd data-path>Automatic filename on microSD</dd></div><div><dt>Written</dt><dd data-size>0 bytes</dd></div></dl><section data-details hidden><h3>Handshake observations</h3><p data-observed role="status">No observation received yet.</p><dl class="details"><div><dt>EAPOL pair AP</dt><dd data-eapol-ap>Not observed</dd></div><div><dt>PMKID AP</dt><dd data-pmkid-ap>Not observed</dd></div></dl><p class="muted">An observed pair or PMKID is not a guarantee of a usable credential capture.</p><h3>Recent AP captures</h3><p data-queue class="muted"></p><dl data-files class="details"></dl></section><p data-status role="status">Ready</p><div class="toolbar dialog-actions"><button data-start class="primary">Start recording</button><button data-stop disabled>Stop and save</button><button data-browse>Browse saved captures</button><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s);let running=false,closed=false,needsStop=false,stopRequested=false,closeWanted=false,ticket=null,selectedFilter=0,finish,lastPath='',browsePath=null;
 const done=new Promise(resolve=>finish=resolve);
 const message=(text,error=false)=>{if(!closed){$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);}};
 const disconnected=()=>{closed=true;dialog.close();};
 link.addEventListener('disconnected',disconnected);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener('disconnected',disconnected);dialog.remove();if(!running)finish(browsePath);},{once:true});
 const perform=async start=>{
  if(running||closed||!link.connected)return;running=true;$('[data-browse]').disabled=true;$('[data-filter]').disabled=true;$('[data-start]').disabled=true;$('[data-stop]').disabled=!start;
  try{
   if(start){
    needsStop=true;stopRequested=false;ticket=null;message('Starting capture…');
    const filter=Number($('[data-filter]').value||0);selectedFilter=filter;$('[data-details]').hidden=filter<3;$('[data-files]').replaceChildren();$('[data-observed]').textContent='No observation received yet.';$('[data-eapol-ap]').textContent='Not observed';$('[data-pmkid-ap]').textContent='Not observed';$('[data-queue]').textContent='Waiting for capture data…';
    if(!Number.isInteger(filter)||filter<0||filter>4)throw Error('Invalid capture filter.');
    const reply=await link.command(1,0xb0,Uint8Array.of(filter));
    if(closed)return;
    if(reply.length!==4||new DataView(reply.buffer,reply.byteOffset,4).getUint32(0,true)===0)throw Error('Invalid capture ticket.');ticket=reply.slice();
   }
   for(;;){
    if(closed||!link.connected)return;
    const isStop=stopRequested||!ticket;
    const reply=await link.command(1,isStop?0xb2:0xb1,isStop?new Uint8Array():ticket);
    if(closed)return;
    const value=parseWifiSdCapture(reply);
    if(ticket&&value.ticket!==new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true))throw Error('Capture session changed.');
    lastPath=value.path;$('[data-path]').textContent=value.path||'Waiting for file';$('[data-size]').textContent=value.bytes.toLocaleString()+' bytes';
    const stateText=stopRequested&&value.pending?'Stopping capture… waiting for file close':value.state===4&&!value.path?'Capture cancelled before file creation':STATES[value.state];
    message(stateText+(value.error?' · 0x'+(value.error>>>0).toString(16):''),!!value.error);
    if(!value.pending)needsStop=false;
    if(selectedFilter>=3&&ticket&&value.state>=2&&(!stopRequested||!value.pending)){
     try{
      const details=parseWifiCaptureDetails(await link.command(1,0xb3,ticket));if(closed)return;
      if(details.ticket!==value.ticket)throw Error('Capture details belong to another session.');
      $('[data-queue]').textContent=`${details.frames} frames saved · ${details.pending} queued · peak ${details.peak} · ${details.dropped} dropped · ${details.discarded} discarded. Showing up to 8 recent APs.`;
      $('[data-files]').replaceChildren();
      for(const file of details.files){const row=document.createElement('div'),name=document.createElement('dt'),info=document.createElement('dd');name.textContent=file.filename;info.textContent=`${file.bssid} · ${file.frames} frames · ${file.hasSsid?'SSID identified':'Hidden/unknown SSID'}`;row.append(name,info);$('[data-files]').append(row);}
      if(!details.files.length)$('[data-queue]').textContent+=' No AP files saved yet.';
     }catch(error){if(closed)return;$('[data-queue]').textContent='Capture details unavailable: '+error.message;}
    }
    if(selectedFilter>=3&&ticket&&value.state===2&&!stopRequested){
     try{
      const observed=parseWifiMonitor(await link.command(0,5,Uint8Array.of(0xee,0xee)));
      if(closed)return;
      $('[data-observed]').textContent=`Channel ${observed.channel} · ${observed.packets} packets · EAPOL pair: ${observed.handshake?'observed':'not observed'} · PMKID: ${observed.pmkid?'observed':'not observed'}`;
      $('[data-eapol-ap]').textContent=observed.handshake?'Observed · address not queried':'Not observed';
      $('[data-pmkid-ap]').textContent=observed.pmkid?'Observed · address not queried':'Not observed';
      for(const [present,op,selector] of [[observed.handshake,0x34,'[data-eapol-ap]'],[observed.pmkid,0x32,'[data-pmkid-ap]']]){
       if(closed||stopRequested||!link.connected)break;
       if(!present){$(selector).textContent='Not observed';continue;}
       try{
        const address=parseWifiObservationBssid(await link.command(1,op,new Uint8Array()));
        if(closed)return;
        $(selector).textContent=address;
       }catch(error){if(closed)return;$(selector).textContent='Address unavailable: '+error.message;}
      }

     }catch(error){if(closed)return;$('[data-observed]').textContent='Observations unavailable: '+error.message;$('[data-eapol-ap]').textContent='Observation unavailable';$('[data-pmkid-ap]').textContent='Observation unavailable';}
    }
    if(!value.pending)break;
    await wait(POLL_MS);
   }
  }catch(error){message(error.message+' Use Stop to retry cleanup.',true);}
  finally{
   running=false;if(closed){finish(browsePath);return;}
   if(closeWanted&&!needsStop){dialog.close();return;}
   $('[data-browse]').disabled=needsStop||!link.connected;$('[data-filter]').disabled=needsStop;$('[data-start]').disabled=needsStop;$('[data-stop]').disabled=!needsStop;$('[data-stop]').textContent=needsStop?'Retry stop and save':'Stop and save';
  }
 };
 $('[data-browse]').onclick=()=>{
  if(running||needsStop||closed||!link.connected)return;
  browsePath=lastPath?(selectedFilter>=3?lastPath:lastPath.slice(0,lastPath.lastIndexOf('/'))):'/sdcard/wifi';
  dialog.close();
 };
 $('[data-start]').onclick=()=>perform(true);
 $('[data-stop]').onclick=()=>{if(closed||!link.connected)return;stopRequested=true;message('Stopping capture… waiting for file close');$('[data-stop]').disabled=true;if(!running)return perform(false);};
 const close=()=>{closeWanted=true;if(!needsStop&&!running){dialog.close();return;}stopRequested=true;message('Closing the capture file…');if(!running)return perform(false);};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 document.body.append(dialog);dialog.showModal();return await done;
}
