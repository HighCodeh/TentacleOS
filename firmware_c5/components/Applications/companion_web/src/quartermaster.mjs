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

import {icon} from './icons.mjs';
import {jcmkLogo,biscuitshopLogo} from './quartermaster_logos.mjs';
export const quartermasterThemes=Object.freeze(['Follow system','Dark','Light','BWM','WDGWars']);
const THEME_COLORS=[null,['#04070a','#0d1317','#f5b301','#eaf1ed','#889992','#202d34'],['#f6f7f4','#e9ece7','#845a00','#121816','#525f59','#bac2bb'],['#000000','#120405','#fd0000','#ffeeea','#c4807c','#5c1012'],['#000000','#080a14','#00e5ff','#e0e0e0','#8b949e','#004854']];
const CONTROL=0x8b, STATUS=0x8c, POLL_MS=750;
const UPLOAD_SITES=['WiGLE','WDGWars','Wardrift'];
const UPLOAD_STATES=['Ready','Preparing','Connecting','Uploading','Awaiting receipt','Accepted','Already received','Failed','Cancelled'];
const UPLOAD_ERRORS=['','Connect Wi-Fi first','Set the device clock','Secure connection failed','API key not accepted','Rate limited; retry later','File exceeds service limit','Service rejected file','Unrecognized service reply','Connection timed out','SD read or receipt save failed','Set API keys in Settings','Upload service busy','Receipt unknown; check service'];
const HOME_ICONS=['wifi','radio','folder','lora','gpio','settings','subghz','bluetooth'];
export const quartermasterSections=Object.freeze(['Wardrive','Recon','Logs','Radio','Hardware','Settings','Stats','Node']);
export const quartermasterKeyLabels=Object.freeze(['WiGLE API Name','WiGLE API Token','WDGWars API Key','Wardrift API Key']);
export const quartermasterControls=Object.freeze({start:0,stop:1,pause:2,quiet:3,baud:4});
export function parseQuartermaster(bytes,page=0){
 if(!(bytes instanceof Uint8Array)||!bytes.length||bytes.length>1024)throw Error('Invalid Quartermaster reply.');
 let value;try{value=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(bytes));}catch{throw Error('Invalid Quartermaster JSON.');}
 if(!value||Array.isArray(value)||typeof value!=='object')throw Error('Invalid Quartermaster snapshot.');
 if(page===42){
  if(value.version!==1||!Number.isInteger(value.kind)||value.kind<0||value.kind>1||!Number.isInteger(value.state)||value.state<0||value.state>7||![0,1].includes(value.active)||![0,1,2,3].includes(value.owner)||typeof value.message!=='string'||value.message.length>63||!Array.isArray(value.cores)||value.cores.length>4)throw Error('Invalid node status.');
  for(const key of ['channel','pending','observed','sent','persisted','rejected','dropped','invalid','radio_errors'])if(!Number.isSafeInteger(value[key])||value[key]<0||value[key]>0xffffffff)throw Error('Invalid node counter.');
  if(value.channel>177||value.pending>8)throw Error('Invalid node range.');
  for(const core of value.cores)if(!core||typeof core.address!=='string'||!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(core.address)||!Number.isInteger(core.rssi)||core.rssi< -128||core.rssi>0)throw Error('Invalid node core.');
  return value;
 }
 if(page===41){
  if(value.version!==1||!Number.isInteger(value.theme)||value.theme<0||value.theme>=quartermasterThemes.length||value.name!==quartermasterThemes[value.theme])throw Error('Invalid Quartermaster theme.');
  return value;
 }
 if(page>=19){
  const uint=(key,max=0xffffffff)=>{if(!Number.isSafeInteger(value[key])||value[key]<0||value[key]>max)throw Error('Invalid receiver counter.');};
  const str=(key,max)=>{if(typeof value[key]!=='string'||value[key].length>max)throw Error('Invalid receiver text.');};
  if(value.version!==1||page>40)throw Error('Invalid receiver version.');
  if(page===19||page===20){
   uint('state',3);uint('owner',3);uint('count',page===19?4:16);str('message',63);uint('frequency_hz',1700000000);uint('dropped');
   if(page===19){uint('profile',4);str('preset',32);for(const key of ['bandwidth_khz','sf','packets','errors','malformed'])uint(key);}
   else{uint('mode',1);uint('manual_gain',1);uint('gain_tenth_db',496);uint('tune_step_hz',10000000);if(![10000,100000,1000000,10000000].includes(value.tune_step_hz))throw Error('Invalid tuning step.');for(const key of ['sample_rate','blocks','crc_errors','messages'])uint(key);
    if(!Number.isFinite(value.peak_dbfs)||!Number.isInteger(value.peak_offset_hz)||!Array.isArray(value.spectrum)||value.spectrum.length!==64||value.spectrum.some(bin=>!Number.isInteger(bin)||bin<0||bin>100))throw Error('Invalid spectrum.');}
  }else{
   uint('present',1);
   if(value.present&&page<25){for(const key of ['received_ms','frequency_hz','source','destination','packet_id','type'])uint(key);uint('length',255);uint('protocol',2);uint('header_valid',1);str('bytes',510);
    if(!/^[0-9a-f]*$/i.test(value.bytes)||value.bytes.length!==value.length*2||!Number.isInteger(value.rssi)||value.rssi< -200||value.rssi>0||!Number.isInteger(value.snr)||Math.abs(value.snr)>128)throw Error('Invalid LoRa packet.');
   }else if(value.present){uint('icao',0xffffff);uint('messages');uint('has_altitude',1);str('callsign',8);uint('has_position',1);uint('seen_age_ms');if(value.has_position){uint('position_age_ms',15000);if(!Number.isFinite(value.latitude)||Math.abs(value.latitude)>90||!Number.isFinite(value.longitude)||Math.abs(value.longitude)>180)throw Error('Invalid aircraft position.');}if(!Number.isInteger(value.altitude_ft)||Math.abs(value.altitude_ft)>100000)throw Error('Invalid aircraft altitude.');}
  }
  return value;
 }
 if(page===18){
  if(value.version!==1||![0,1].includes(value.busy)||![0,1].includes(value.listing)||![0,1].includes(value.more)||![0,1,3].includes(value.owner)||
     !Array.isArray(value.logs)||value.logs.length>4||!Number.isInteger(value.site)||value.site<0||value.site>2||
     !Number.isInteger(value.state)||value.state<0||value.state>=UPLOAD_STATES.length||!Number.isInteger(value.error)||value.error<0||value.error>=UPLOAD_ERRORS.length||
     !Number.isInteger(value.list_error)||value.list_error<0||value.list_error>=UPLOAD_ERRORS.length||typeof value.receipt!=='string'||value.receipt.length>63||!/^[a-z0-9_-]*$/i.test(value.receipt))throw Error('Invalid upload status.');
  for(const key of ['cursor','file_id','total','sent','http'])if(!Number.isSafeInteger(value[key])||value[key]<0||value[key]>0xffffffff)throw Error('Invalid upload counter.');
  if(value.total>41943040||value.sent>value.total||(value.http!==0&&value.http<100)||value.http>599)throw Error('Invalid upload progress.');
  for(const row of value.logs)for(const key of ['id','bytes','modified'])if(!row||!Number.isSafeInteger(row[key])||row[key]<0||row[key]>0xffffffff)throw Error('Invalid saved log.');
  return value;
 }
 if(page===17){
  if(value.version!==1||!Number.isInteger(value.present)||value.present<0||value.present>15||
     ![0,1].includes(value.available)||!Number.isInteger(value.sites)||value.sites<0||value.sites>3||typeof value.upload_supported!=='boolean'||
     Object.keys(value).some(key=>!['version','present','available','sites','upload_supported'].includes(key)))throw Error('Invalid upload-key status.');
  return value;
 }
 if(page===0){
  if(value.version!==1)throw Error('Quartermaster needs compatible firmware.');
  if(![0,1,3].includes(value.owner))throw Error('Invalid Quartermaster owner.');
  for(const key of ['active','running','finishing','paused','quiet','gps','gps_online','storage','wifi','ble','saturated'])
   if(value[key]!==0&&value[key]!==1)throw Error('Invalid Quartermaster state.');
  for(const key of ['wifi_unique','ble_unique','rows','observations','unlocated','alerts','storage_errors','dropped','invalid','elapsed_s','baud','recent_count','alert_pages','quiet_s','gps_errors','alert_suppressed'])
   if(!Number.isSafeInteger(value[key])||value[key]<0||value[key]>0xffffffff)throw Error('Invalid Quartermaster counter.');
  if(value.alert_pages>8||value.recent_count>8||typeof value.message!=='string'||value.message.length>96)throw Error('Invalid Quartermaster summary.');
 }else if(Object.keys(value).length){
  if(typeof value.name!=='string'||value.name.length>34||typeof value.address!=='string'||!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(value.address)||
     ![1,2,3].includes(value.source)||!Number.isInteger(value.rssi)||value.rssi< -128||value.rssi>127)throw Error('Invalid Quartermaster observation.');
  if(page<=8 && (!Number.isSafeInteger(value.id)||value.id<1||typeof value.category!=='string'||typeof value.reason!=='string'||value.reason.length>96||![0,1,2].includes(value.confidence)||![0,1].includes(value.located)))throw Error('Invalid Quartermaster alert.');
 }
 if(value.gps){
  for(const key of ['satellites','hdop','speed_kmh','gps_age_ms'])if(!Number.isFinite(value[key])||value[key]<0)throw Error('Invalid GPS quality.');
 }
 if(value.gps||value.located){
  if(!Number.isFinite(value.latitude)||Math.abs(value.latitude)>90||!Number.isFinite(value.longitude)||Math.abs(value.longitude)>180)throw Error('Invalid Quartermaster position.');
 }
 return value;
}
export function createQuartermasterClient(link){
 return {
  async status(page=0){if(!Number.isInteger(page)||page<0||page>42)throw Error('Invalid snapshot page.');return parseQuartermaster(await link.command(0,STATUS,new Uint8Array([page])),page);},
  async node(action,value=0){
   if(!Number.isInteger(action)||action<0||action>2||!Number.isInteger(value)||value<0||value>(action===0?1:action===1?0:3))throw Error('Invalid node control.');
   return parseQuartermaster(await link.command(0,CONTROL,new Uint8Array([12,action,value])),42);
  },
  async theme(value){
   if(!Number.isInteger(value)||value<0||value>=quartermasterThemes.length)throw Error('Invalid theme.');
   return parseQuartermaster(await link.command(0,CONTROL,new Uint8Array([11,value])),41);
  },
  async radio(action){
   if(!Number.isInteger(action)||action<0||action>10)throw Error('Invalid receiver action.');
   return parseQuartermaster(await link.command(0,CONTROL,new Uint8Array([9,action])),action<3?19:20);
  },
  async stopRadios(){return parseQuartermaster(await link.command(0,CONTROL,new Uint8Array([10])),19);},
  async upload(action,id=0,site=0){
   if(!['list','start','cancel'].includes(action)||!Number.isInteger(id)||id<0||id>0xffffffff||!Number.isInteger(site)||site<0||site>2)throw Error('Invalid upload action.');
   const payload=new Uint8Array(action==='list'?5:action==='start'?6:1);payload[0]=action==='list'?6:action==='start'?7:8;
   if(action==='start')payload[1]=site;if(action!=='cancel')new DataView(payload.buffer).setUint32(action==='list'?1:2,id,true);
   return parseQuartermaster(await link.command(0,CONTROL,payload),18);
  },
  async setKey(field,value){
   if(!Number.isInteger(field)||field<0||field>3||typeof value!=='string'||value.length>256||
      /[^\x21-\x7e]/.test(value)||(field===0&&value.includes(':')))throw Error('Use a valid key with up to 256 visible characters.');
   const payload=new Uint8Array(2+value.length);payload[0]=5;payload[1]=field;
   for(let i=0;i<value.length;i++)payload[i+2]=value.charCodeAt(i);
   try{return parseQuartermaster(await link.command(0,CONTROL,payload),17);}finally{payload.fill(0);}
  },
  async control(action){if(!Object.hasOwn(quartermasterControls,action))throw Error('Invalid Quartermaster action.');return parseQuartermaster(await link.command(0,CONTROL,new Uint8Array([quartermasterControls[action]])));}
 };
}
export async function showQuartermaster(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
 const client=createQuartermasterClient(link),dialog=document.createElement('dialog');dialog.className='editor-dialog quartermaster-dialog';
 dialog.innerHTML=`<div class="panel-head"><div><h2>Quartermaster</h2><p data-drive>Ready</p><p data-live-alert aria-live="polite"></p><p data-status role="status"></p></div></div>
 <div data-home class="quartermaster-home">${quartermasterSections.map((name,index)=>'<button data-nav="'+name+'">'+icon(HOME_ICONS[index])+'<span>'+name+'</span></button>').join('')}</div>
 <style>
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]){background:var(--qm-bg);color:var(--qm-text)}
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]) button,
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]) input,
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]) select{background:var(--qm-surface);color:var(--qm-text);border:1px solid var(--qm-rule)}
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]) button:focus-visible{outline:2px solid var(--qm-accent)}
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]) :is(p,.muted,dt){color:var(--qm-muted)}
 .quartermaster-dialog[data-qm-theme]:not([data-qm-theme="0"]) :is(h3,h4,a){color:var(--qm-accent)}
 </style>
 <section data-pane="Wardrive" hidden><h3>Wardrive</h3><dl class="details"><div><dt>Wi-Fi / BLE</dt><dd data-counts>—</dd></div><div><dt>Saved / unlocated</dt><dd data-rows>—</dd></div></dl><div class="toolbar"><button data-action="start">Start drive</button><button data-action="stop">Save & stop</button><button data-action="pause">Pause</button></div></section>
 <section data-pane="Recon" hidden><h3>Recon · Drive Alerts</h3><h4>Recent devices</h4><div data-recent></div><h4 data-alert-title>No alerts</h4><p data-alert-name></p><p data-alert-reason></p><p data-alert-detail class="muted"></p><div class="toolbar"><button data-prev>Previous alert</button><button data-next>Next alert</button></div><p class="notice">Received names and identities are evidence, not authenticated identification.</p></section>
 <section data-pane="Logs" hidden><h3>Saved drives</h3><p>Only completed logs with located observations are shown. The current drive keeps recording.</p><div data-logs></div><div class="toolbar"><button data-logs-first>Refresh / first</button><button data-logs-next>Next logs</button></div><label>Upload destination<select data-upload-site><option value="0">WiGLE · wigle.net</option><option value="1">WDGWars · wdgwars.pl</option><option value="2">Wardrift · wardrift.net</option></select></label><p data-upload-selection>Select a saved log.</p><div class="toolbar"><button data-upload-start disabled>Upload selected log</button><button data-upload-cancel disabled>Cancel upload</button></div><progress data-upload-progress max="100" value="0" aria-label="Upload progress"></progress><p data-upload-status role="status"></p><p data-upload-error role="alert"></p><p class="notice">Connect Highboy to Wi-Fi before opening Quartermaster. Acceptance confirms receipt; processing and map updates can happen later. Original logs remain on the SD card.</p></section>
 <section data-pane="Radio" hidden><h3>Receivers</h3><p>Wardriving and alerts continue while these receivers run. Start a drive to save received packets and aircraft reports with local GPS fixes.</p>
 <article class="qm-radio-card"><h4>LoRa · SX1262</h4><p data-lora-status role="status">Reading receiver…</p><div class="toolbar"><button data-radio="0">Listen</button><button data-radio="1">Stop LoRa</button><button data-radio="2">Next preset</button></div><div data-lora-packets></div></article>
 <article class="qm-radio-card"><h4>RTL-SDR · R820T2</h4><p data-sdr-status role="status">Reading receiver…</p><div class="toolbar"><button data-radio="3">Listen</button><button data-radio="4">Stop SDR</button><button data-radio="5">Switch spectrum / ADS-B</button><button data-radio="6">Next preset</button><button data-radio="7">Frequency −</button><button data-radio="8">Frequency +</button><button data-radio="9">Change step</button><button data-radio="10">Change gain</button></div><p data-sdr-settings></p><p>Stop SDR to change its settings. Wardriving and alerts continue.</p><div data-spectrum class="qm-spectrum" role="img" aria-label="Relative RF spectrum"></div><div data-aircraft></div></article>
 <p data-radio-error role="alert"></p><p class="notice">Receive only. LoRa listens to one preset at a time; headers do not authenticate senders. Spectrum levels are relative dBFS. ADS-B shows CRC-valid DF17 identity, barometric altitude and airborne positions from recent even/odd pairs. Positions expire after 15 seconds; surface positions are not decoded. Connect the dongle to the bottom USB-C port; bias-T stays off. USB Companion and USB SDR need the same port: use native controls or BLE Companion for SDR.</p></section>
 <section data-pane="Hardware" hidden><h3>Hardware</h3><dl class="details"><div><dt>GPS</dt><dd data-gps>—</dd></div><div><dt>GPS quality</dt><dd data-gps-quality>—</dd></div><div><dt>Receivers</dt><dd data-radios>—</dd></div></dl><p>Wi-Fi WebUI can hold the Wi-Fi radio; BLE Companion can hold Bluetooth. USB Companion allows both receivers.</p></section>
 <section data-pane="Settings" hidden><h3>Settings</h3><label>Theme<select data-theme>${quartermasterThemes.map((name,i)=>`<option value="${i}">${name}</option>`).join('')}</select></label><button data-theme-save>Apply theme</button><p data-theme-result role="status"></p><dl class="details"><div><dt>Quiet</dt><dd data-quiet>Off</dd></div><div><dt>GPS baud</dt><dd data-baud>—</dd></div></dl><div class="toolbar"><button data-action="quiet">Quiet</button><button data-action="baud">Next GPS baud</button></div><h4>Keys</h4><p data-key-status>Reading key status…</p><label>Service credential<select data-key-field>${quartermasterKeyLabels.map((name,index)=>'<option value="'+index+'">'+name+'</option>').join('')}</select></label><label>New value<input type="password" data-key-value maxlength="256" autocomplete="off" spellcheck="false" placeholder="Saved values are never returned"></label><div class="toolbar"><button data-key-save>Save key</button><button data-key-remove>Remove key</button></div><p data-key-result role="status"></p><p class="notice">Prefer entering keys on the device or over USB. Host Link authenticates commands but does not encrypt Web/BLE payloads. Keys are stored on the device and are not tested online. Upload a completed drive from Logs.</p></section>
 <section data-pane="Stats" hidden><h3>Current / last drive</h3><dl class="details"><div><dt>Suppressed alerts</dt><dd data-suppressed>0</dd></div><div><dt>Dropped / storage errors</dt><dd data-errors>—</dd></div></dl><p>Historical totals are not available in this port.</p></section>
 <section data-pane="Node" hidden><h3>Node mode</h3><p>A dedicated C5 radio mode. Save the local drive and close Wi-Fi before starting; the selected core supplies GPS and stores observations. Use USB or BLE Companion for node control.</p><article><h4><img src="${jcmkLogo}" alt="JUSTCALLMEKOKO" width="40" height="40" class="qm-node-logo"> JCMK Dual Band Wardriver</h4><p>Passive 2.4 / 5 GHz · native channel assignments · core persistence receipts</p><div class="toolbar"><button data-node-start>Start JCMK node</button><button data-node-stop>Stop node</button></div><label>Discovered core<select data-node-core></select></label><button data-node-pair>Pair selected core</button><p data-node-status role="status"></p><p data-node-counts></p><p data-node-error role="alert"></p></article><article><h4><img src="${biscuitshopLogo}" alt="Biscuit Shop" width="40" height="40" class="qm-node-logo"> Biscuit Ultra / Pro</h4><p>Passive Wi-Fi node using the manager’s channel plan. Save this device in your manager’s node list, pair, then start its Wi-Fi wardrive. Encrypted sessions and BLE roles are unsupported. Sent records have no storage receipt.</p><button data-biscuit-start>Start Biscuit node</button></article></section>
 <div class="toolbar"><button data-home-back hidden>Home · keep recording</button><button data-close>Close Quartermaster</button></div>`;
 const $=selector=>dialog.querySelector(selector);
 let keyBusy=false,removeArmed=false;
 let radioViews=[null,null],radioCancelSent=false,radioSection=false;
 let uploadView=null,selectedLog=null,uploadArmed=false,uploadCancelSent=false,logsSignature='',logsRequested=false;
 let closed=false,closing=false,busy=false,active=false,owner=0,selectedId=0,alerts=[],recent=[],resolveDone;
 const done=new Promise(resolve=>resolveDone=resolve);
 const message=(text,error=false)=>{$('[data-status]').textContent=text;$('[data-status]').classList.toggle('error',error);};
 const section=name=>{
  radioSection=name==='Radio';nodeSection=name==='Node';
  for(const item of quartermasterSections)$('[data-pane="'+item+'"]').hidden=item!==name;
  $('[data-home]').hidden=!!name;$('[data-home-back]').hidden=!name;
  if(name==='Logs')logsRequested=true;
  removeArmed=false;$('[data-key-remove]').textContent='Remove key';
  if(name!=='Settings')$('[data-key-value]').value='';
  uploadArmed=false;$('[data-upload-start]').textContent='Upload selected log';
 };
 for(const name of quartermasterSections)$('[data-nav="'+name+'"]').onclick=()=>section(name);
 $('[data-home-back]').onclick=()=>section(null);
 let nodeView=null,nodeSignature='',nodeSection=false;
 const renderNode=view=>{
  nodeView=view;$('[data-node-status]').textContent=(view.kind===1?'Biscuit: ':'JCMK: ')+(view.message||['Off','Searching','Choose core','Awaiting assignment','Scanning','Stopping','Error','Unavailable'][view.state]);
  $('[data-node-counts]').textContent=`Observed ${view.observed} · Sent ${view.sent} · ${view.kind===1?'Storage: check Biscuit log':'Saved by core '+view.persisted} · Rejected ${view.rejected} · Dropped ${view.dropped}`;
  $('[data-node-start]').disabled=$('[data-biscuit-start]').disabled=!!view.active||active;
  $('[data-node-stop]').disabled=!view.active||view.owner!==1;
  $('[data-node-pair]').disabled=view.state!==2||view.owner!==1||!view.cores.length;
  const signature=JSON.stringify(view.cores);
  if(signature!==nodeSignature){nodeSignature=signature;const select=$('[data-node-core]');select.replaceChildren();view.cores.forEach((core,index)=>{const option=document.createElement('option');option.value=String(index);option.textContent=core.address+' · '+core.rssi+' dBm';select.append(option);});}
 };
 const nodeRequest=async(action,value=0)=>{
  if(busy||closed)return;busy=true;
  try{const view=await client.node(action,value);if(!closed){renderNode(view);$('[data-node-error]').textContent='';}}
  catch{if(!closed)$('[data-node-error]').textContent='Node control unavailable. Save the drive, close Wi-Fi, and check ownership.';}finally{busy=false;}
 };
 $('[data-node-start]').onclick=()=>nodeRequest(0);
 $('[data-biscuit-start]').onclick=()=>nodeRequest(0,1);
 $('[data-node-stop]').onclick=()=>nodeRequest(1);
 $('[data-node-pair]').onclick=()=>nodeRequest(2,Number($('[data-node-core]').value||0));
 let themeSeen=-1;
 const renderTheme=view=>{
  if(themeSeen===view.theme)return;themeSeen=view.theme;
  $('[data-theme]').value=String(view.theme);
  const keys=['--qm-bg','--qm-surface','--qm-accent','--qm-text','--qm-muted','--qm-rule'];
  keys.forEach((key,i)=>{if(view.theme)dialog.style.setProperty(key,THEME_COLORS[view.theme][i]);else dialog.style.removeProperty(key);});
  dialog.dataset.qmTheme=String(view.theme);
 };
 $('[data-theme-save]').onclick=async()=>{
  if(busy||closed)return;busy=true;
  try{const view=await client.theme(Number($('[data-theme]').value));if(!closed){renderTheme(view);$('[data-theme-result]').textContent='Theme saved.';}}
  catch{if(!closed)$('[data-theme-result]').textContent='Theme was not saved. Try again.';}finally{busy=false;}
 };
 const keyStatus=status=>{
  $('[data-key-status]').textContent=quartermasterKeyLabels.map((name,index)=>name+': '+((status.present&(1<<index))?'saved':'not set')).join(' · ');
  $('[data-key-save]').disabled=$('[data-key-remove]').disabled=keyBusy||!status.available;
 };
 const updateKey=async clear=>{
  if(busy||keyBusy||closed)return;
  if(clear&&!removeArmed){removeArmed=true;$('[data-key-remove]').textContent='Confirm removal';return;}
  const field=Number($('[data-key-field]').value||0),value=clear?'':$('[data-key-value]').value;
  if(!clear&&!value){$('[data-key-result]').textContent='Enter a replacement value first.';return;}
  keyBusy=busy=true;removeArmed=false;$('[data-key-remove]').textContent='Remove key';
  $('[data-key-save]').disabled=$('[data-key-remove]').disabled=true;
  try{const status=await client.setKey(field,value);if(!closed){keyStatus(status);$('[data-key-result]').textContent=clear?'Key removed.':'Key saved; not tested online.';}}
  catch{if(!closed)$('[data-key-result]').textContent='Key was not saved. Check the connection and try again.';}
  finally{$('[data-key-value]').value='';keyBusy=busy=false;if(!closed)$('[data-key-save]').disabled=$('[data-key-remove]').disabled=false;}
 };
 $('[data-key-save]').onclick=()=>updateKey(false);$('[data-key-remove]').onclick=()=>updateKey(true);
 $('[data-key-field]').onchange=()=>{removeArmed=false;$('[data-key-remove]').textContent='Remove key';$('[data-key-value]').value='';};
 const renderUpload=view=>{
  uploadView=view;
  const signature=JSON.stringify(view.logs);
  if(signature!==logsSignature){logsSignature=signature;const list=$('[data-logs]');list.replaceChildren();
   for(const row of view.logs){const button=document.createElement('button');button.textContent='Session '+row.id.toString(16).padStart(8,'0')+' · '+Math.ceil(row.bytes/1024)+' KB';
    button.className='quartermaster-log';button.setAttribute('aria-pressed',String(selectedLog?.id===row.id));
    button.onclick=()=>{for(const item of list.children)item.setAttribute('aria-pressed','false');button.setAttribute('aria-pressed','true');selectedLog=row;uploadArmed=false;$('[data-upload-start]').textContent='Upload selected log';$('[data-upload-selection]').textContent='Selected: '+row.id.toString(16).padStart(8,'0');$('[data-upload-start]').disabled=!!uploadView?.busy;};list.append(button);}
  }
  $('[data-upload-start]').disabled=!!view.busy||!selectedLog;
  $('[data-upload-cancel]').disabled=!view.busy||!!view.listing||view.owner!==1;
  $('[data-logs-first]').disabled=!!view.busy;$('[data-logs-next]').disabled=!!view.busy||!view.more;
  $('[data-upload-progress]').value=view.total?Math.min(100,Math.floor(view.sent*100/view.total)):0;
  $('[data-upload-status]').textContent=view.listing?'Reading saved logs…':UPLOAD_SITES[view.site]+': '+UPLOAD_STATES[view.state]+' · '+view.sent+' / '+view.total+' bytes'+(view.http?' · HTTP '+view.http:'')+(view.receipt?' · '+view.receipt:'');
  $('[data-upload-error]').textContent=UPLOAD_ERRORS[view.list_error]||UPLOAD_ERRORS[view.error]||(!view.logs.length?'No completed, located logs on this page.':'');
 };
 const uploadRequest=async(action,id=0,site=0)=>{
  if(busy||closed)return;busy=true;
  try{const view=await client.upload(action,id,site);if(!closed)renderUpload(view);}catch{if(!closed)$('[data-upload-error]').textContent='Upload control unavailable. Check connection or ownership.';}finally{busy=false;}
 };
 $('[data-logs-first]').onclick=()=>uploadRequest('list');
 $('[data-logs-next]').onclick=()=>uploadRequest('list',uploadView?.logs.at(-1)?.id||0);
 $('[data-upload-site]').onchange=()=>{uploadArmed=false;$('[data-upload-start]').textContent='Upload selected log';};
 $('[data-upload-start]').onclick=()=>{
  if(!selectedLog||busy||uploadView?.busy)return;
  if(!uploadArmed){uploadArmed=true;$('[data-upload-start]').textContent='Confirm upload to '+UPLOAD_SITES[Number($('[data-upload-site]').value||0)];return;}
  uploadArmed=false;$('[data-upload-start]').textContent='Upload selected log';return uploadRequest('start',selectedLog.id,Number($('[data-upload-site]').value||0));
 };
 $('[data-upload-cancel]').onclick=()=>uploadRequest('cancel');
 const radioOwned=()=>radioViews.some(view=>view?.owner===1);
 const renderRadio=(view,index)=>{
  radioViews[index]=view;
  const states=['Off','Starting / stopping','Receiving','Needs attention'];
  const own=view.owner===0?' · controlled on Highboy':view.owner===1?' · Companion':view.owner===3?' · Console':'';
  const label=index?'[data-sdr-status]':'[data-lora-status]';
  $(label).textContent=states[view.state]+own+' · '+(view.frequency_hz/1e6).toFixed(3)+' MHz · '+(index?(view.mode?'ADS-B':'Spectrum')+' · '+view.messages+' messages · '+view.dropped+' IQ losses':view.preset+' · '+view.packets+' packets · '+(view.errors+view.malformed)+' rejected · '+view.dropped+' log drops')+' · '+view.message;
  for(const action of index?[3,4,5,6,7,8,9,10]:[0,1,2])$('[data-radio="'+action+'"]').disabled=(action===1||action===4)?view.owner!==1:view.owner!==2;
  if(index){
   $('[data-sdr-settings]').textContent='Step '+(view.tune_step_hz/1000)+' kHz · Requested gain '+(view.manual_gain?(view.gain_tenth_db/10).toFixed(1)+' dB':'automatic');
   for(const action of [6,7,8])$('[data-radio="'+action+'"]').disabled=view.owner!==2||!!view.mode;
   const graph=$('[data-spectrum]');graph.replaceChildren();graph.hidden=!!view.mode||view.state!==2;
   for(const height of view.spectrum){const bar=document.createElement('span');bar.style.height=Math.max(1,height)+'%';graph.append(bar);}
   graph.setAttribute('aria-label','Spectrum peak '+view.peak_dbfs.toFixed(1)+' dBFS, offset '+Math.round(view.peak_offset_hz/1000)+' kHz');
  }
 };
 for(let action=0;action<11;action++)$('[data-radio="'+action+'"]').onclick=async()=>{
  if(busy||closed)return;busy=true;
  try{renderRadio(await client.radio(action),action<3?0:1);$('[data-radio-error]').textContent='';}
  catch{$('[data-radio-error]').textContent='Receiver control unavailable. Stop its current owner, or check the connection.';}
  finally{busy=false;}
 };
 const pollRadios=async()=>{
  for(let index=0;index<2;index++){
   const view=await client.status(19+index);if(closed)return;renderRadio(view,index);
   if(!radioSection)continue;
   const list=$(index?'[data-aircraft]':'[data-lora-packets]');list.replaceChildren();
   for(let i=0;i<view.count;i++){
    const item=await client.status((index?25:21)+i);if(closed)return;if(!item.present)continue;
    const row=document.createElement('p');
    row.textContent=index?item.icao.toString(16).toUpperCase().padStart(6,'0')+' · '+(item.callsign||'No callsign')+' · '+(item.has_altitude?item.altitude_ft+' ft':'Altitude unknown')+' · '+item.messages+' reports · '+(item.has_position?item.latitude.toFixed(5)+', '+item.longitude.toFixed(5)+' · position '+Math.floor(item.position_age_ms/1000)+' s old':'Waiting for position pair')+' · heard '+Math.floor(item.seen_age_ms/1000)+' s ago':item.length+' bytes · '+item.rssi+' dBm · SNR '+item.snr+' dB · source '+item.source.toString(16).padStart(8,'0')+' · '+item.bytes;
    list.append(row);
   }
  }
 };
 const showAlert=()=>{
  $('[data-live-alert]').textContent=alerts[0]?'Latest alert: '+alerts[0].category:'';
  let index=alerts.findIndex(item=>item.id===selectedId);if(index<0)index=0;
  const alert=alerts[index];selectedId=alert?.id||0;
  $('[data-alert-title]').textContent=alert?alert.category+' · '+(index+1)+' / '+alerts.length:'No alerts';
  $('[data-alert-name]').textContent=alert?.name||'';$('[data-alert-reason]').textContent=alert?.reason||'';
  $('[data-alert-detail]').textContent=alert?alert.address+' · '+(alert.source===1?'Wi-Fi':'BLE')+' · '+alert.rssi+' dBm · '+(alert.located?'GPS saved':'No GPS fix at observation'):'';
  $('[data-prev]').disabled=$('[data-next]').disabled=alerts.length<2;
 };
 const showRecent=()=>{
  const list=$('[data-recent]');list.replaceChildren();
  for(const item of recent){const row=document.createElement('p');row.textContent=(item.name||'(unnamed)')+' · '+item.address+' · '+(item.source===1?'Wi-Fi ch '+item.channel:'BLE')+' · '+item.rssi+' dBm';list.append(row);}
 };
 const render=state=>{
  active=!!state.active;owner=state.owner;
  $('[data-drive]').textContent=(state.finishing?'Saving / preparing':state.running?(state.paused?'Paused':'Recording'):'Stopped')+' · '+state.elapsed_s+' s';
  $('[data-counts]').textContent=state.wifi_unique+' / '+state.ble_unique+(state.saturated?' · cache full':'');
  $('[data-rows]').textContent=state.rows+' / '+state.unlocated;
  $('[data-gps]').textContent=state.gps?state.latitude.toFixed(5)+', '+state.longitude.toFixed(5):state.gps_online?'Waiting for fix':'No GPS data';
  $('[data-radios]').textContent=(state.wifi?'Wi-Fi ready':'Wi-Fi unavailable')+' · '+(state.ble?'BLE ready':'BLE unavailable');
  $('[data-quiet]').textContent=state.quiet?state.quiet_s+' s remaining':'Off';$('[data-baud]').textContent=state.baud;
  $('[data-gps-quality]').textContent=(state.gps?state.satellites+' satellites · HDOP '+state.hdop.toFixed(1)+' · '+state.speed_kmh.toFixed(1)+' km/h · '+state.gps_age_ms+' ms':'No valid fix')+' · '+state.gps_errors+' NMEA errors';
  $('[data-suppressed]').textContent=state.alert_suppressed;
  $('[data-errors]').textContent=state.dropped+' / '+state.storage_errors;
  for(const action of ['start','stop','pause','quiet','baud']){
   const button=$('[data-action="'+action+'"]');
   button.disabled=busy||closing||(state.active&&state.owner!==1)||(action==='start'||action==='baud'?!!state.active:action==='stop'?!state.active:action==='pause'?!state.running||!!state.finishing:false);
  }
  $('[data-action="pause"]').textContent=state.paused?'Resume':'Pause';
  message(state.message,!!state.storage_errors);
 };
 const request=async action=>{
  if(busy||closed)return;busy=true;
  try{const state=await client.control(action);if(!closed)render(state);}catch(error){if(!closed)message(error.message+' · Check receiver ownership or use USB Companion.',true);}finally{busy=false;}
 };
 for(const action of Object.keys(quartermasterControls))$('[data-action="'+action+'"]').onclick=()=>request(action);
 const navigate=delta=>{if(!alerts.length)return;const index=Math.max(0,alerts.findIndex(item=>item.id===selectedId));selectedId=alerts[(index+delta+alerts.length)%alerts.length].id;showAlert();};
 $('[data-prev]').onclick=()=>navigate(-1);$('[data-next]').onclick=()=>navigate(1);
 const close=()=>{closing=true;if((!active||owner!==1)&&!(uploadView?.busy&&uploadView.owner===1)&&!radioOwned()&&!(nodeView?.active&&nodeView.owner===1)&&!busy){dialog.close();return;}message('Saving and releasing receivers before closing…');};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
 const disconnected=()=>{$('[data-key-value]').value='';dialog.close();};link.addEventListener?.('disconnected',disconnected);
 dialog.addEventListener('close',()=>{$('[data-key-value]').value='';closed=true;link.removeEventListener?.('disconnected',disconnected);dialog.remove();resolveDone();},{once:true});
 document.body.append(dialog);dialog.showModal();
 void(async()=>{
  while(!closed){
   if(!busy){busy=true;
    try{
     if(closing&&nodeView?.active&&nodeView.owner===1)await client.node(1);
     if(closing&&radioOwned()&&!radioCancelSent){await client.stopRadios();radioCancelSent=true;}
     if(closing&&uploadView?.busy&&uploadView.owner===1&&!uploadCancelSent){await client.upload('cancel');uploadCancelSent=true;}
     const state=closing&&active&&owner===1?await client.control('stop'):await client.status();if(closed)break;
     if(nodeSection||nodeView?.active||closing){try{const view=await client.status(42);if(!closed)renderNode(view);}catch{if(!closed)$('[data-node-error]').textContent='Node status unavailable.';}}
     try{const view=await client.status(41);if(!closed)renderTheme(view);}catch{if(!closed)$('[data-theme-result]').textContent='Theme settings unavailable.';}
     const next=[];for(let page=1;page<=state.alert_pages;page++){const alert=await client.status(page);if(alert.id)next.push(alert);}
     const devices=[];for(let index=0;index<state.recent_count;index++){const item=await client.status(9+index);if(item.address)devices.push(item);}
     try{const keys=await client.status(17);if(closed)break;keyStatus(keys);}
     catch{if(!closed){$('[data-key-status]').textContent='Key storage unavailable; drive status remains live.';$('[data-key-save]').disabled=$('[data-key-remove]').disabled=true;}}
     try{const upload=await client.status(18);if(!closed){renderUpload(upload);if(logsRequested&&!upload.busy&&!closing){logsRequested=false;renderUpload(await client.upload('list'));}}}catch{if(!closed)$('[data-upload-error]').textContent='Upload status unavailable; recording status remains live.';}
     try{await pollRadios();}catch{if(!closed)$('[data-radio-error]').textContent='Receiver status unavailable; drive status remains live.';}
     if(closed)break;alerts=next;recent=devices;busy=false;render(state);showAlert();showRecent();
     if(closing&&(!state.active||state.owner!==1)&&!(uploadView?.busy&&uploadView.owner===1)&&!radioOwned()&&!(nodeView?.active&&nodeView.owner===1)){
      if(state.owner===1&&state.storage_errors){closing=false;message('Save incomplete. Review the errors and session files before closing.',true);}
      else{dialog.close();break;}
     }
    }catch(error){if(!closed){message(error.message+' · Retry Save & stop if a drive was running.',true);closing=false;}}
    finally{busy=false;}
   }
   await wait(POLL_MS);
  }
 })();
 await done;
}
