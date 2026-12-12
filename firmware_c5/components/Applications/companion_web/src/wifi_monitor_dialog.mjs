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


import {WifiMonitorSession} from './wifi_monitor.mjs';
import {WifiPcapCapture} from './wifi_pcap.mjs';
const POLL_MS=1000;
export async function showWifiMonitor(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog wifi-monitor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Wi-Fi packet monitor</h2><p class="muted">Live counters · current Highboy AP channel</p></div></div><div class="wifi-monitor-body"><p class="notice">Monitoring preserves the current AP/STA channel so your browser stays connected. It does not hop channels. Optional PCAP records are held in this browser (up to 8 MiB / 32,768 packets), not on the microSD. Timestamps reflect browser receipt, not radio capture time.</p><label class="check"><input type="checkbox" data-record> Record PCAP in browser</label><div class="toolbar"><button data-start class="primary">Start monitor</button><button data-stop disabled>Stop</button><button data-refresh disabled>Refresh</button></div><p data-record-status role="status">PCAP recording disabled.</p><button data-export disabled>Download PCAP</button><dl data-stats class="details wifi-monitor-stats"></dl><p data-status role="status">Ready. No capture is running.</p></div><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector),status=$('[data-status]');
 let session=new WifiMonitorSession(link),busy=false,closing=false,disposed=false,timer=null,finish,capture=null,isRecording=false;
 const done=new Promise(resolve=>finish=resolve);
 const clear=()=>{if(timer!==null)clearTimeout(timer);timer=null;};
 const controls=()=>{
  $('[data-start]').disabled=busy||closing||session.used||!link.connected;
  $('[data-stop]').disabled=busy||closing||!session.used||!link.connected;
  $('[data-refresh]').disabled=busy||closing||!session.id||session.closing||!link.connected;
  $('[data-close]').disabled=closing;
  $('[data-record]').disabled=busy||closing||session.used;
  $('[data-export]').disabled=!capture?.records.length;

 };
 const fail=error=>{status.textContent=error.message;status.classList.add('error');};
 const poll=async()=>{
  timer=null;if(disposed||closing||busy||!link.connected)return;
  busy=true;controls();
  try{
   const value=await session.read();if(disposed||closing||!value)return;renderCapture();
   $('[data-stats]').replaceChildren();
   for(const [name,text] of [['Packets',value.packets],['Last channel',value.channel||'Waiting for a packet'],['Last RSSI',value.packets?value.rssi+' dBm':'—'],['Observed APs',value.accessPoints],['Beacons',value.beacons],['Probe requests',value.probeRequests],['Probe responses',value.probeResponses],['Data frames',value.data],['Control frames',value.control],['Management frames',value.management],['Deauthentication frames',value.deauths],['2.4 GHz packets',value.band2],['5 GHz packets',value.band5]]){
    const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=String(text);row.append(dt,dd);$('[data-stats]').append(row);
   }
   status.textContent='Monitoring the current radio channel.';status.classList.remove('error');timer=setTimeout(poll,POLL_MS);
  }catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)controls();}
 };
 const renderCapture=()=>{
  $('[data-record-status]').textContent=capture?`${capture.records.length.toLocaleString()} packets · ${(capture.bytes/1024).toFixed(1)} KiB · ${capture.discarded} discarded partial/invalid frames${capture.full?' · Buffer full; stopping capture. Download the retained packets.':''}`:'PCAP recording disabled.';
  $('[data-export]').disabled=!capture?.records.length;
 };
 const stream=event=>{
  const {category,op,payload}=event.detail;
  if(category!==1||op!==0x25||!isRecording||closing||disposed||!capture)return;
  capture.accept(payload);
  if(capture.full){isRecording=false;void stop(false);}
 };
 link.addEventListener('stream',stream);
 $('[data-export]').onclick=()=>{
  if(!capture?.records.length)return;
  const url=URL.createObjectURL(capture.blob()),anchor=document.createElement('a');
  anchor.href=url;anchor.download='highboy-wifi-'+new Date().toISOString().replace(/[:.]/g,'-')+'.pcap';
  document.body.append(anchor);anchor.click();anchor.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);
 };
 $('[data-start]').onclick=async()=>{
  if(busy||closing||disposed||session.used||!link.connected)return;
  clear();session=new WifiMonitorSession(link);capture=$('[data-record]').checked?new WifiPcapCapture():null;isRecording=!!capture;renderCapture();busy=true;controls();$('[data-stats]').replaceChildren();status.textContent='Starting monitor…';status.classList.remove('error');
  try{await session.start(!!capture);if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){isRecording=false;capture?.discard();if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)controls();}
 };
 const stop=async(closeAfter)=>{
  if(closing||disposed)return;closing=true;isRecording=false;capture?.discard();renderCapture();clear();controls();status.textContent='Stopping monitor…';
  try{await session.stop();if(disposed)return;status.textContent='Monitor stop acknowledged. Last counters retained.';status.classList.remove('error');if(closeAfter)dialog.close();}
  catch(error){if(!disposed)fail(error);}
  finally{closing=false;if(!disposed)controls();}
 };
 $('[data-stop]').onclick=()=>stop(false);$('[data-close]').onclick=()=>stop(true);$('[data-refresh]').onclick=()=>{clear();void poll();};
 dialog.addEventListener('cancel',event=>{event.preventDefault();void stop(true);});
 const lost=()=>{isRecording=false;capture?.discard();closing=true;session.closing=true;clear();controls();void session.tail.then(()=>{if(disposed)return;if(!capture?.records.length){dialog.close();return;}closing=false;renderCapture();fail(Error('Connection lost. Completed packets are retained for download.'));controls();});};
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;clear();link.removeEventListener('disconnected',lost);link.removeEventListener('stream',stream);dialog.remove();void session.tail.then(finish);},{once:true});
 document.body.append(dialog);dialog.showModal();controls();await done;
}
