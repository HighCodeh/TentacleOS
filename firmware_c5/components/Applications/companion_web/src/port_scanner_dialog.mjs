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


import {PortScanSession,portScanStates,portScanFeedback} from './port_scanner.mjs';
const POLL_MS=750,PAGE_SIZE=4;
const resultStates=['OPEN','OPEN | FILTERED','FILTERED'];
export async function showPortScanner(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog port-scanner-dialog';
 dialog.innerHTML=`<div class="panel-head"><div><h2>Network port scanner</h2><p class="muted">TCP / UDP · native Highboy scanner</p></div></div>
 <form class="form" data-setup><fieldset><div class="form-grid"><label>Targets<select data-target-mode><option value="0">Gateway</option><option value="1">Single IP</option><option value="2" selected>Local network</option><option value="3">IP interval</option><option value="4">CIDR network</option></select></label><label>Protocol<select data-protocol><option value="0">TCP</option><option value="1">UDP</option><option value="2" selected>TCP + UDP</option></select></label></div>
 <label data-target-label>Address<input data-target maxlength="47" autocomplete="off" spellcheck="false"></label><div class="form-grid"><label>Ports<select data-port-mode><option value="0">Common ports</option><option value="1">Custom ports / ranges</option><option value="2">All 1–65535</option></select></label><label data-ports-label>Port list<input data-ports maxlength="191" placeholder="22,80,443,8000-8100" autocomplete="off" spellcheck="false"></label></div>
 <label class="check"><input type="checkbox" data-ping checked> Ping all selected hosts before scanning their ports</label><p class="notice">Hosts that block ping may still be online. UDP silence means OPEN | FILTERED, not a confirmed open port. A new scan of the same interval replaces its saved archive, even if cancelled.</p><button class="primary" type="submit" data-start>Start scan</button></fieldset></form>
 <section data-live hidden><div class="scan-summary"><h3 data-phase>Ready</h3><strong data-ip>—</strong><progress data-progress max="100" value="0"></progress><p data-counts></p><p data-hits></p><p class="muted" data-storage></p></div>
 <div class="toolbar"><label class="check"><input type="checkbox" data-follow checked> Follow latest results</label><button data-prev disabled>← Previous</button><span data-page></span><button data-next disabled>Next →</button></div>
 <div class="scan-table"><table><thead><tr><th>Host / port</th><th>Protocol</th><th>State</th><th>Banner</th></tr></thead><tbody data-results></tbody></table></div>
 <p class="muted">Live preview retains the latest 128 results. The complete or partial scan is saved to the archive shown above when storage is available.</p>
 <div class="toolbar"><button data-stop>Stop scan</button><button data-edit disabled>Configure another scan</button><button data-refresh>Refresh results</button></div></section>
 <p data-status role="status">An established Wi-Fi uplink is required. Opening this screen sends no probes.</p><div class="dialog-actions"><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector),setup=$('[data-setup]'),live=$('[data-live]'),status=$('[data-status]'),close=$('[data-close]');
 let session=new PortScanSession(link),timer,finish,closing=false,stopping=false,polling=false,disposed=false,starting=false,offset=0,lastBusy=false;
 const done=new Promise(resolve=>finish=resolve);
 const error=reason=>{status.textContent=reason.message;status.classList.add('error');};
 const resetResults=()=>{
  clearTimeout(timer);offset=0;lastBusy=false;
  $('[data-phase]').textContent='Starting scan…';$('[data-ip]').textContent='—';$('[data-progress]').value=0;
  for(const selector of ['[data-counts]','[data-hits]','[data-storage]','[data-page]'])$(selector).textContent='';
  $('[data-results]').replaceChildren();
  for(const selector of ['[data-prev]','[data-next]','[data-stop]','[data-edit]'])$(selector).disabled=true;
 };
 const formState=()=>{const mode=Number($('[data-target-mode]').value),custom=Number($('[data-port-mode]').value)===1;$('[data-target-label]').hidden=mode===0||mode===2;$('[data-target]').required=mode!==0&&mode!==2;$('[data-target]').placeholder=mode===3?'192.168.0.10-192.168.0.40':mode===4?'192.168.0.0/24':'192.168.0.10';$('[data-ports-label]').hidden=!custom;$('[data-ports]').required=custom;};
 $('[data-target-mode]').onchange=formState;$('[data-port-mode]').onchange=formState;formState();
 const poll=async()=>{
  if(polling||closing||stopping||disposed||starting)return;polling=true;clearTimeout(timer);
  try{
   const snapshot=await session.status();if(closing||stopping||disposed)return;lastBusy=snapshot.busy;
   const discovery=snapshot.ping&&!snapshot.discovered;
   $('[data-phase]').textContent=portScanStates[snapshot.state]+(snapshot.busy?(discovery?' · 1/2 Ping discovery':` · ${snapshot.protocol?'UDP':'TCP'} ports`):'');
   $('[data-ip]').textContent=snapshot.ip||'—';
   const complete=discovery?snapshot.hostsProbed:snapshot.hostsDone,total=snapshot.hostsTotal;
   $('[data-progress]').value=total?Math.min(100,100*complete/total):0;
   $('[data-counts]').textContent=discovery?`${snapshot.hostsProbed}/${snapshot.hostsTotal} hosts probed · ${snapshot.hostsResponded} replied · ping batch ${snapshot.probeCount}`:`${snapshot.hostsDone}/${total} hosts · ${snapshot.portsDone}/${snapshot.portsTotal} checks on this host · ${snapshot.hostsSkipped} skipped`;
   $('[data-hits]').textContent=`${snapshot.found} confirmed open · ${snapshot.uncertain} open | filtered · ${snapshot.filtered} filtered`;
   $('[data-storage]').textContent=`${snapshot.saved} records saved${snapshot.archive?' · '+snapshot.archive:''}${snapshot.storageError?' · Storage error 0x'+(snapshot.storageError>>>0).toString(16):''}`;
   offset=$('[data-follow]').checked?Math.max(0,Math.floor((snapshot.stored-1)/PAGE_SIZE)*PAGE_SIZE):Math.min(offset,Math.max(0,Math.floor((snapshot.stored-1)/PAGE_SIZE)*PAGE_SIZE));
   const page=await session.results(offset);if(closing||stopping||disposed)return;
   const rows=$('[data-results]');rows.replaceChildren();
   for(const item of page.rows){const row=document.createElement('tr');const values=[`${item.ip}:${item.port}`,item.protocol?'UDP':'TCP',resultStates[item.state],item.banner||'—'];values.forEach((value,index)=>{const cell=document.createElement('td');cell.textContent=value;cell.setAttribute('data-label',['Host / port','Protocol','State','Banner'][index]);row.append(cell);});rows.append(row);}
   if(!page.rows.length){const row=document.createElement('tr'),cell=document.createElement('td');cell.colSpan=4;cell.textContent=discovery&&snapshot.busy?'Discovering hosts before checking ports…':snapshot.busy?'No port results yet.':'No port results collected.';row.append(cell);rows.append(row);}
   $('[data-page]').textContent=page.total?`${offset+1}–${offset+page.rows.length} of ${page.total}`:'0 results';$('[data-prev]').disabled=offset===0;$('[data-next]').disabled=offset+page.rows.length>=page.total;
   $('[data-stop]').disabled=!snapshot.busy||!snapshot.owned;$('[data-edit]').disabled=snapshot.busy;
   status.classList.remove('error');status.textContent=portScanFeedback(snapshot);
   if(snapshot.error)status.classList.add('error');
  }catch(reason){if(!disposed&&!closing){error(reason);$('[data-stop]').disabled=false;}}
  finally{polling=false;if(lastBusy&&!closing&&!stopping&&!disposed)timer=setTimeout(()=>void poll(),POLL_MS);}
 };
 const stop=async exit=>{
  if(closing||stopping||disposed)return;clearTimeout(timer);closing=exit;stopping=true;close.disabled=true;$('[data-stop]').disabled=true;status.textContent='Stopping scan…';
  try{if(link.connected)await session.stop();if(disposed)return;if(exit)dialog.close();else{lastBusy=false;stopping=false;close.disabled=false;await poll();}}
  catch(reason){if(!disposed){error(reason);closing=false;stopping=false;close.disabled=false;$('[data-stop]').disabled=false;close.textContent='Retry stop / close';}}
 };
 setup.onsubmit=async event=>{
  event.preventDefault();if(starting||stopping||closing||disposed)return;starting=true;resetResults();setup.querySelector('fieldset').disabled=true;status.classList.remove('error');status.textContent='Starting scan…';
  try{const config={targetMode:Number($('[data-target-mode]').value),portMode:Number($('[data-port-mode]').value),protocol:Number($('[data-protocol]').value),ping:$('[data-ping]').checked,target:$('[data-target]').value,ports:$('[data-ports]').value};await session.start(config);if(disposed||closing||stopping)return;setup.hidden=true;live.hidden=false;offset=0;starting=false;await poll();}
  catch(reason){if(!disposed&&!closing){error(reason);setup.hidden=true;live.hidden=false;$('[data-stop]').disabled=false;$('[data-edit]').disabled=true;}}
  finally{starting=false;}
 };
 $('[data-stop]').onclick=()=>void stop(false);close.onclick=()=>void stop(true);
 $('[data-refresh]').onclick=()=>void poll();$('[data-follow]').onchange=()=>void poll();
 for(const [selector,delta] of [['[data-prev]',-PAGE_SIZE],['[data-next]',PAGE_SIZE]])$(selector).onclick=()=>{if(polling)return;$('[data-follow]').checked=false;offset=Math.max(0,offset+delta);void poll();};
 $('[data-edit]').onclick=async()=>{if(polling||lastBusy||starting||stopping)return;stopping=true;try{await session.stop();if(disposed||closing)return;session=new PortScanSession(link);live.hidden=true;setup.hidden=false;setup.querySelector('fieldset').disabled=false;status.textContent='Adjust scan options.';}catch(reason){error(reason);}finally{stopping=false;}};
 const lost=()=>{disposed=true;clearTimeout(timer);dialog.close();};
 dialog.addEventListener('cancel',event=>{event.preventDefault();void stop(true);});
 dialog.addEventListener('close',()=>{disposed=true;clearTimeout(timer);link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});link.addEventListener('disconnected',lost);
 document.body.append(dialog);dialog.showModal();await done;
}
