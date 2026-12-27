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

import {createInteractiveAction} from './interactive_action.mjs';
import {confirmAction,requestText} from './confirmation.mjs';
import {webLoginKey, showWebAccount} from './web_account.mjs';
import {DiagnosticHistory} from './diagnostic_history.mjs';
import { showUsbRoute } from './usb_route.mjs';
import {showBleMonitor} from './ble_monitor_dialog.mjs';
import {showBleDetector} from './ble_detector_dialog.mjs';
import {showTracker} from './ble_tracker_dialog.mjs';
import {parseScriptStatus,scriptPermissions,validateScriptFile} from './script_status.mjs';
import {showPowerRegisters} from './power_registers.mjs';
import {showSupply} from './supply.mjs';
import {showI2cScan} from './i2c_scan.mjs';
import {showMotion} from './motion.mjs';
import {showQuartermaster} from './quartermaster.mjs';
import {showRfAudio} from './rf_audio.mjs';
import {showAudioSpectrum} from './audio_spectrum.mjs';
import {showRecorder} from './recorder.mjs';
import {showSpeaker} from './speaker.mjs';
import {showStorageFormat} from './storage_format.mjs';
import {showStorageEject,showStorageRemount} from './storage_eject.mjs';
import {showFlashInfo} from './flash_info.mjs';
import {showIdentity} from './identity.mjs';
import {showPcMonitor} from './pc_monitor.mjs';
import {showRestart,showDeepSleep,showPowerOff} from './restart.mjs';
import {showSignalInfo,formatSignalRows} from './signal_info.mjs';
import {showC5Status,parseFirmwareState} from './c5_status.mjs';
import {StorageSummary} from './storage_summary.mjs';
import {showStorageTest} from './storage_test.mjs';
import {showStorageInfo} from './storage_info.mjs';
import {showClock} from './clock_settings.mjs';
import {showAuthenticator} from './authenticator.mjs';
import {showVideoInfo} from './video_info.mjs';
import {showPlayerVolume} from './player_volume.mjs';
import {adjacentTrack,switchTrack} from './player_queue.mjs';
import {pickMusicLibrary} from './music_library.mjs';
import {PlayerSequence} from './player_sequence.mjs';
import { showRfidNative } from './rfid_native_dialog.mjs';
import { rfidFileListHint, rfidFileRequest } from './rfid_native.mjs';
import { encodeTagRecord, parseTagLibrary, encodeTagID } from './rfid_library.mjs';
import { parseTag, parseAntennaStatus, renderTag } from './rf_tags.mjs';
import {parseIdentifiedNFC,showNFCIdentificationSave} from './nfc_identified.mjs';
import { showGatt } from './gatt_dialog.mjs';
import { builtinThemes, applyTheme, themeFromPath } from './themes.mjs';
import { previewTextFile } from './text_preview.mjs';
import { showImagePreview } from './image_preview.mjs';
import { showMouse, showKeyboard } from './mouse_dialog.mjs';
import { keyboardLayouts, encodeBadUSBRun } from './badusb.mjs';
import { ledColorNames, parseLEDColors, encodeLEDColors } from './led_colors.mjs';
import { parseBattery, requestCharging } from './battery.mjs';
import { icon } from './icons.mjs';
import { Connection } from './connection.mjs';
import { concat } from './protocol.mjs';
import { listPage, listPageInfo, downloadFile, uploadFile } from './files.mjs';
import { readBluetoothPreset, saveBluetoothPreset } from './bluetooth_config.mjs';
import { listSavedNetworks, forgetSavedNetwork } from './saved_networks.mjs';
import { HoldTransmission } from './hold_transmission.mjs';
import { SettingsQueue, saveSettings } from './settings_queue.mjs';
import { RadioSurvey } from './radio_survey.mjs';
import { parseChargeLimits, encodeChargeLimit } from './charge_limits.mjs';
import { parseWifi, parseBluetooth, parseWifiIdentity, parseHotspotStatus, parseBluetoothIdentity } from './radios.mjs';
import {showWifiMonitor} from './wifi_monitor_dialog.mjs';
import {showWifiSdCapture} from './wifi_sd_capture.mjs';
import { showPortScanner } from './port_scanner_dialog.mjs';
import { showPortArchives } from './port_archive_dialog.mjs';
import { showGpio } from './gpio_dialog.mjs';
import { showHeaderSpi } from './header_spi_dialog.mjs';
import { showHotspotSettings } from './hotspot_dialog.mjs';
import { showWiFiRegion } from './wifi_region_dialog.mjs';
import { showEthernetSharing } from './ethernet_dialog.mjs';
import { showWallpaper } from './wallpaper_dialog.mjs';
import { parseSubGHzConfig, encodeSubGHzFrequency, encodeSubGHzThreshold, subGHzFieldText } from './subghz_config.mjs';
import { navigation, frequencies, presets } from './catalog.mjs';
import { pickFile } from './file_picker.mjs';
import {loadBurst,sendBurst} from './ir_burst.mjs';
import {acBrands,acModes,acFans,encodeAcState} from './ir_ac.mjs';
import {loadUniversal,sendUniversal} from './ir_universal.mjs';
import { irProtocols, encodeIrRename, parseIrCapture, parseIrLibrary, serializeIrCapture, parseIrRaw, serializeIrRawCapture } from './infrared.mjs';
import { showLoRaLab } from './lora_lab_dialog.mjs';
import { showNfcDictionary } from './nfc_dictionary.mjs';
import { showNfcP2p } from './nfc_p2p.mjs';
import { showNfcConfig } from './nfc_config.mjs';
import { showNfcProtocol } from './nfc_protocol_dialog.mjs';
import { showNfcCreate } from './nfc_create.mjs';
import { showNfcApdu } from './nfc_apdu_dialog.mjs';
import { showNfcEmv } from './nfc_emv_dialog.mjs';
import { showClassicReader } from './nfc_classic.mjs';
import { encodeSavedSignal, savedSignalUnavailable, deleteSavedSignal } from './subghz_config.mjs';
import { showNFCLibrary } from './nfc_library.mjs';
import { showNFCArchive } from './nfc_archive.mjs';
import { showLoRaMessage } from './lora_message.mjs';
import { showTraceroute } from './lora_traceroute.mjs';
import { bindLoRaAlerts } from './lora_alerts.mjs';
import { bindLoRaPosition } from './lora_position.mjs';
import { parseLoRaTelemetry, parseMeshtasticChannel, encodeMeshtasticChannel, parseMeshtasticOptions, parseLoRaNodes, parseLoRaStatus, parseMeshConfig, encodeMeshConfig } from './lora.mjs';
import { TerminalLog } from './terminal_log.mjs';
import { parseDiagnostics, parseBootMap, parseLastCrash } from './diagnostics.mjs';
import { SpectrumView, spectrumCommands, parseSpectrumStatus } from './spectrum.mjs';
import { ScreenFrames } from './screen.mjs';

const link = new Connection();
const encode = value => new TextEncoder().encode(value);
const decode = value => new TextDecoder().decode(value);
const $ = selector => document.querySelector(selector);

let page = 'home', busy = false, refreshTimer, toastTimer, connectionEpoch = 0;
let refreshTask = null, navigationSequence = 0;
const state = {battery:null, charging:false, p4:'—', c5:'—', wifi:'—', bluetooth:'—'};
const events = [];
const storageSummary = new StorageSummary(link);
storageSummary.changed=applyState;
let filePath = '/sdcard', savedUpdateHost = '';

$('#app').innerHTML = `<div class="shell"><aside class="sidebar"><div class="brand">HIGH BOY<small>COMPANION / WEB</small></div><section class="device"><div class="device-top"><div class="device-icon">${icon('radio')}</div><div><strong>Highboy</strong><div class="status" id="side-status"><i class="dot"></i><span>Not connected</span></div></div></div><div class="battery-label"><span>Battery</span><span id="battery-label">—</span></div><progress id="battery" max="100" value="0"></progress></section><nav aria-label="Main navigation">${navigation.map(([id,name])=>`<button data-page="${id}">${icon(id)}${name}</button>`).join('')}</nav><div class="sidebar-bottom">Your Highboy. Your tools.<br>Authenticated local connection.</div></aside><main class="main"><header class="topbar"><div><h1 id="page-title">Dashboard</h1><p id="page-subtitle">Overview and quick actions</p></div><button class="primary" id="connect">Connect Highboy</button></header><div id="content"></div></main></div><div class="dialog" id="pair-dialog" hidden><section class="dialog-box" role="dialog" aria-modal="true" aria-labelledby="pair-title"><div class="device-icon">${icon('radio')}</div><h2 id="pair-title">Meet your Highboy.</h2><p>Log in to the WebUI on your Highboy. Initial username and password: octobit. Change them in Configuration → WebUI account.</p><form id="pair-form"><label>Username<input id="pair-user" autocomplete="username" spellcheck="false" maxlength="32" required placeholder="octobit"></label><label>Password<input id="pair-key" type="password" autocomplete="current-password" maxlength="128" required></label><p id="pair-error" class="error" hidden></p><div class="dialog-actions"><button type="button" id="pair-cancel">Cancel</button><button class="primary" type="submit">Log in</button></div></form></section></div><div class="toast" id="toast" role="status" hidden></div>`;

function notify(message, error=false) {
  const toast = $('#toast'); toast.textContent=message; toast.classList.toggle('error',error); toast.hidden=false;
  clearTimeout(toastTimer); toastTimer=setTimeout(()=>{toast.hidden=true;},6000);
}
function record(message) {
  events.unshift({message, time:new Date().toLocaleTimeString()}); events.splice(30);
  renderActivity();
}
function renderActivity() {
  const list=$('#activity'); if(!list)return;
  list.replaceChildren();
  if(!events.length){const empty=document.createElement('p');empty.className='empty';empty.textContent='Your activity will appear here.';list.append(empty);return;}
  for(const event of events.slice(0,8)){const row=document.createElement('li');const name=document.createElement('span');name.textContent=event.message;const time=document.createElement('time');time.textContent=event.time;row.append(name,time);list.append(row);}
}
async function run(work, success) {
  if(busy)return; busy=true;
  const epoch=connectionEpoch;
  try{await work();if(epoch===connectionEpoch&&success){record(success);notify(success);}}
  catch(error){if(epoch===connectionEpoch){notify(error.message,true);record(error.message);}}
  finally{busy=false;}
}
const interactiveAction=createInteractiveAction({background:()=>refreshTask,busy:()=>busy,run,notify});
function runInteractive(work, success) {
  const epoch=connectionEpoch,sequence=navigationSequence,content=$('#content').firstElementChild;
  return interactiveAction(work,success,()=>link.connected&&epoch===connectionEpoch&&sequence===navigationSequence&&content===$('#content').firstElementChild);
}
function panel(title,subtitle,body){return `<section class="panel"><div class="panel-head"><div><h2>${title}</h2>${subtitle?`<small>${subtitle}</small>`:''}</div></div>${body}</section>`;}
function action(name, id, label){return `<button data-page="${id}">${icon(name)}${label}</button>`;}
let loraPositionEditor=null,meshcorePositionEditor=null,loraAlertsEditor=null;
function render(){
  loraAlertsEditor?.dispose();loraAlertsEditor=null;
  loraPositionEditor?.dispose();loraPositionEditor=null;
  meshcorePositionEditor?.dispose();meshcorePositionEditor=null;
  const current=navigation.find(([id])=>id===page);
  $('#page-title').textContent=current?.[1]||(page==='update'?'Firmware update':page==='badusb'?'BadUSB':'Highboy');
  $('#page-subtitle').textContent=page==='home'?'Overview and quick actions':page==='badusb'?'HID / BadUSB':'Control your device from one place';
  for(const button of document.querySelectorAll('nav button'))button.classList.toggle('selected',button.dataset.page===(page==='badusb'?'usb':page));
  const content=$('#content');
  if(page==='home'){
    content.innerHTML=`<div class="cards">${[['wifi','Wi-Fi','wifi-state','Radio state from C5'],['bluetooth','Bluetooth','ble-state','Radio state from C5'],['radio','Device','device-state','Authenticated Companion'],['folder','Storage','storage-state','Waiting for a card query']].map(([glyph,title,id,caption])=>`<section class="card">${icon(glyph)}<h3>${title}</h3><strong id="${id}">—</strong><small${id==='storage-state'?' id="storage-detail"':''}>${caption}</small>${id==='storage-state'?'<progress id="storage-usage" max="100" value="0" hidden aria-label="microSD space used"></progress>':''}</section>`).join('')}</div><div class="grid">${panel('Quick actions','Your most-used tools, a click away',`<div class="actions">${action('wifi','wifi','Wi-Fi tools')}${action('bluetooth','bluetooth','Bluetooth')}${action('radio','subghz','Sub-GHz')}${action('folder','folder','File manager')}${action('screen','screen','Remote screen')}${action('terminal','terminal','Terminal')}</div>`)}${panel('Recent activity','Events from this browser session','<ul class="activity" id="activity"></ul>')}${panel('Device information','Live firmware information','<dl class="details"><div><dt>P4 firmware</dt><dd id="p4-version">—</dd></div><div><dt>C5 firmware</dt><dd id="c5-version">—</dd></div><div><dt>Connection</dt><dd id="detail-connection">—</dd></div><div><dt>Battery</dt><dd id="detail-battery">—</dd></div></dl>')}${panel('Make it yours','Manage your Highboy',`<div class="actions">${action('settings','settings','Settings')}${action('update','update','Firmware')}${action('folder','folder','Saved captures')}</div>`)}</div>`;
    applyState();renderActivity();
  } else if(page==='folder')renderFiles();
  else if(page==='terminal')renderTerminal();
  else if(page==='settings')renderSettings();
  else if(page==='update')renderUpdate();
  else if(page==='wifi'||page==='bluetooth')renderRadioScan();
  else if(page==='screen')renderScreen();
  else if(['nfc','rfid','infrared','subghz'].includes(page))renderRadioTools();
  else if(page==='usb')renderHID();
  else if(page==='badusb')renderBadUSB();
  else if(page==='scripts')renderScripts();
  else if(page==='player')renderPlayer();
  else if(page==='gpio')renderGpio();
  else if(page==='dev')renderDeveloper();
  else if(page==='lora')renderLoRa();
  else renderCategory();

}
function applyState(){
  const text=(id,value)=>{const el=$(id);if(el)el.textContent=value;};
  const battery=state.battery===null?'—':`${state.battery}%${state.charging?' · Charging':''}`;
  text('#detail-connection',link.connected?'Local network · authenticated':'Not connected');
  text('#battery-label',battery);$('#battery').value=state.battery??0;
  text('#wifi-state',state.wifi);text('#ble-state',state.bluetooth);text('#device-state',link.connected?'Connected':'Not connected');text('#storage-state',link.connected?storageSummary.value.label:'Not connected');text('#storage-detail',link.connected?storageSummary.value.detail:'Connect to query the microSD');const storageUsage=$('#storage-usage');if(storageUsage){storageUsage.hidden=!link.connected||storageSummary.value.percent===null;storageUsage.value=storageSummary.value.percent??0;}text('#p4-version',state.p4);text('#c5-version',state.c5);text('#detail-battery',battery);
}
async function refresh(){
  if(!link.connected||busy)return;
  const epoch=connectionEpoch;
  const current=()=>link.connected&&epoch===connectionEpoch;
  const task=run(async()=>{
    let firmware,radio;
    try{
    const data=await link.command(0,0x46);
    if(!current())return;
    firmware=parseFirmwareState(data);
    radio=await link.command(0,2);
    if(!current())return;
    if(radio.length<4)throw new Error('Invalid radio status.');
    }catch(error){
      if(current()){resetDeviceState();state.wifi='Unavailable';state.bluetooth='Unavailable';applyState();}
      throw error;
    }
    Object.assign(state,firmware);
    state.wifi=radio[1]?'Connected':radio[0]?'On':'Off';state.bluetooth=radio[2]?'On':'Off';applyState();
    if(page==='home')await storageSummary.refresh();
    if(!current())return;
    if(page==='update')await readUpdate();
    if(page==='badusb')await readScriptStatus();
    if(page==='scripts')await readLuaStatus(true);
    if(page==='player')await readPlayerStatus();
    if(page==='dev'){await readDiagnostics();if(page==='dev')await readDeveloperBattery();}
    if(page==='settings')await readBattery();
    if(page==='lora'&&link.connected)await readLoRaStatus();
    if(page==='subghz')await readAnalyzerStatus();
  });
  refreshTask=task;
  try{await task;}finally{if(refreshTask===task)refreshTask=null;}
}
function resetDeviceState(){
  Object.assign(state,{battery:null,charging:false,p4:'—',c5:'—',wifi:'—',bluetooth:'—'});
}
function setConnected(){
  if(!link.connected)for(const id of ['charge-enable','charge-pause','player-play','player-pause','player-stop','player-seek','player-previous','player-next']){const control=$('#'+id);if(control)control.disabled=true;}
  if(!link.connected&&page==='player'&&$('#player-status'))$('#player-status').textContent='Disconnected. Reconnect to confirm playback state.';
  $('#connect').textContent=link.connected?'Disconnect':'Connect Highboy';
  $('#side-status').classList.toggle('online',link.connected);
  $('#side-status span').textContent=link.connected?'Connected via Wi-Fi':'Not connected';applyState();
}
let pairingAttempt=0;
function resetPairingForm(){
  const button=$('#pair-form button[type="submit"]');
  button.disabled=false;button.textContent='Log in';
  $('#pair-error').hidden=true;
}
$('#connect').onclick=()=>{if(link.connected)void link.close();else{pairingAttempt++;resetPairingForm();$('#pair-dialog').hidden=false;$('#pair-user').focus();}};
$('#pair-cancel').onclick=()=>{pairingAttempt++;$('#pair-dialog').hidden=true;$('#pair-key').value='';resetPairingForm();void link.close();};
$('#pair-form').onsubmit=async event=>{
  event.preventDefault();const button=event.submitter??$('#pair-form button[type="submit"]');
  if(button.disabled)return;
  const attempt=++pairingAttempt,current=()=>attempt===pairingAttempt&&!$('#pair-dialog').hidden;
  const username=$('#pair-user').value,password=$('#pair-key').value;$('#pair-key').value='';$('#pair-error').hidden=true;
  button.disabled=true;button.textContent='Connecting…';
  try{const key=await webLoginKey(username,password);if(!current())return;await link.open(key);if(!current()||!link.connected)return;$('#pair-dialog').hidden=true;record('Companion connected');await refresh();}
  catch(error){if(current()){$('#pair-error').textContent=error.message==='Pairing timed out.'?'Login failed. Check your username and password, then try again.':error.message;$('#pair-error').hidden=false;}}
  finally{if(attempt===pairingAttempt){button.disabled=false;button.textContent='Log in';}}
};
link.addEventListener('connected',()=>{connectionEpoch++;resetDeviceState();storageSummary.reset();setConnected();render();clearInterval(refreshTimer);refreshTimer=setInterval(refresh,5000);});
link.addEventListener('disconnected',event=>{connectionEpoch++;resetDeviceState();playerSequence.cancel();storageSummary.reset();loraPositionEditor?.setActive(false);meshcorePositionEditor?.setActive(false);clearInterval(refreshTimer);setConnected();record(event.detail);});
async function leavePage(){
 const epoch=connectionEpoch,origin=page;
 const current=()=>connectionEpoch===epoch&&page===origin&&link.connected;
 playerSequence.cancel();
  disposeSurvey();
  if(!link.connected)return;
  if(screenRunning)await stopScreen();
  if(!current())return;await stopRadio();
  if(!current())return;
  if(page==='infrared')await link.command(8,0x23);
  if(!current())return;
  if(page==='subghz'){await link.command(9,0x0f);if(!current())return;spectrumView=null;}
  if(page==='player'){
    await link.command(10,0x11);if(!current())return;
    const deadline=Date.now()+5000;
    while(current()){const status=await link.command(10,0x13);if(!current())return;if(status.length!==18||status[0]>1)throw new Error('Invalid player stop status.');if(!status[0])break;if(Date.now()>=deadline)throw new Error('Audio is still stopping. Try again shortly.');await new Promise(resolve=>setTimeout(resolve,100));}
  }
  if(!current())return;
  if(page==='scripts'){
    await link.command(0,0x5f);if(!current())return;
    const deadline=Date.now()+5000;
    for(;;){
      if(!current())return;
      const status=await link.command(0,0x5e);if(!current())return;
      if(status.length<16)throw new Error('Invalid interpreter status.');
      if(!status[0])break;
      if(Date.now()>=deadline)throw new Error('Script is still stopping. Try again shortly.');
      await new Promise(resolve=>setTimeout(resolve,100));
    }
  }
}
document.addEventListener('click',event=>{
  const button=event.target.closest('[data-page]');if(!button)return;
  if(busy&&!refreshTask){notify('Wait for the current operation, or cancel the transfer.');return;}
  const sequence=++navigationSequence;if(button.dataset.page===page)return;
  const destination=button.dataset.page,origin=page,epoch=connectionEpoch,content=$('#content');
  const current=()=>sequence===navigationSequence&&page===origin&&connectionEpoch===epoch&&$('#content')===content;
  void (async()=>{
    if(busy&&refreshTask){await refreshTask;if(!current())return;}
    if(busy){notify('Wait for the current operation, or cancel the transfer.');return;}
    let ready=false;await run(async()=>{try{await leavePage();ready=current();}catch(error){if(current())throw error;}});
    if(ready&&current()){page=destination;render();}
  })();
});
window.addEventListener('pagehide',()=>{void link.close();});

let fileOffset = 0, filePages = [], cancelTransfer = false;
link.addEventListener('disconnected',()=>{cancelTransfer=true;});
function renderFiles(){
  $('#content').innerHTML=panel('Files','Device storage · transfers use bounded chunks',`<div class="toolbar"><button id="file-sd">MicroSD</button><button id="file-assets">Internal assets</button><span id="file-access" role="status"></span><label class="file-view-toggle"><input type="checkbox" id="file-grid">Grid view</label></div><div class="toolbar"><button id="file-up">↑ Parent</button><input id="file-path" aria-label="Folder path"><button id="file-refresh">Open</button></div><div class="toolbar"><button id="file-upload">Upload file</button><input type="file" id="upload-input" hidden><button id="file-mkdir">New folder</button><button id="transfer-cancel" hidden>Cancel transfer</button></div><p id="file-progress" role="status"></p><progress id="file-transfer" max="100" value="0" hidden></progress><div id="file-results" class="empty">Connect and open a folder to browse files.</div><div class="toolbar"><button id="file-previous" disabled>← Previous</button><button id="file-next" disabled>Next →</button></div>`);
  $('#file-path').value=filePath;
  const field=$('#file-path'),epoch=connectionEpoch;
  const current=()=>page==='folder'&&link.connected&&connectionEpoch===epoch&&$('#file-path')===field;
  const act=work=>{if(current())return runInteractive(work);};
  const first=()=>act(()=>{fileOffset=0;filePages=[];return loadFiles();});
  const volume=path=>act(()=>{field.value=path;fileOffset=0;filePages=[];return loadFiles();});
  $('#file-sd').onclick=()=>volume('/sdcard');$('#file-assets').onclick=()=>volume('/assets');
  $('#file-refresh').onclick=first;
  $('#file-grid').onchange=()=>{if(!current())return;const results=$('#file-results');results.className=results.className.replace(/(?:^|\s)file-grid(?=\s|$)/g,'').trim()+($('#file-grid').checked?' file-grid':'');};
  $('#file-up').onclick=()=>act(()=>{const root=filePath==='/assets'||filePath.startsWith('/assets/')?'/assets':'/sdcard';field.value=filePath===root?root:filePath.slice(0,filePath.lastIndexOf('/'))||root;fileOffset=0;filePages=[];return loadFiles();});
  $('#file-previous').onclick=()=>act(()=>{fileOffset=filePages.pop()??0;return loadFiles();});
  $('#file-upload').onclick=()=>{if(!(filePath==='/sdcard'||filePath.startsWith('/sdcard/')))return;return act(()=>$('#upload-input').click());};
  $('#transfer-cancel').onclick=()=>{if(current())cancelTransfer=true;};
  $('#upload-input').onchange=event=>{const file=event.target.files[0];event.target.value='';if(!file||!current()||!(filePath==='/sdcard'||filePath.startsWith('/sdcard/')))return;const folder=filePath;
    const active=()=>current()&&filePath===folder;
    void act(async()=>{try{
      if(!active())return;
      const path=folder.replace(/\/$/,'')+'/'+file.name;
      const stat=await link.command(0,0x41,encode(path));
      if(!active())return;
      if(stat.length!==6)throw new Error('Invalid file status.');
      if(stat[0]&&!await confirmAction(link,{title:'Replace existing file?',message:'Replace '+file.name+' with this upload?',accept:'Replace file'}))return;
      if(!active())return;
      await transfer(()=>uploadFile(link,path,file,(done,total)=>{if(active())transferProgress(done,total);},()=>cancelTransfer||!active()));
      if(!active())return;
      record(`Uploaded ${file.name}`);await loadFiles();
    }catch(error){if(active())throw error;}});
  };
  $('#file-mkdir').onclick=()=>{if(!current()||!(filePath==='/sdcard'||filePath.startsWith('/sdcard/')))return;const folder=filePath;
    const active=()=>current()&&filePath===folder;
    void act(async()=>{try{
      if(!active())return;
      const name=await requestText(link,{title:'New folder',message:'Create a folder in '+folder,label:'Folder name',accept:'Create folder'});
      if(!name||!active())return;
      if(name.includes('/')||name.includes('..')){notify('Enter a single folder name.',true);return;}
      await link.command(0,0x45,encode(folder.replace(/\/$/,'')+'/'+name));
      if(!active())return;
      record('Folder created');notify('Folder created');await loadFiles();
    }catch(error){if(active())throw error;}});
  };
  if(link.connected){fileOffset=0;filePages=[];void run(loadFiles);}
}
function transferProgress(done,total){
  const progress=$('#file-transfer');if(!progress)return;
  progress.value=total?100*done/total:100;
  $('#file-progress').textContent=`${(done/1024).toFixed(1)} / ${(total/1024).toFixed(1)} KiB`;
}
async function transfer(work){
  const cancel=$('#transfer-cancel');
  cancelTransfer=false;cancel.hidden=false;$('#file-transfer').hidden=false;
  try{return await work();}finally{if($('#transfer-cancel')===cancel)cancel.hidden=true;}
}
async function loadFiles(){
  const input=$('#file-path'),target=$('#file-results');
  if(page!=='folder'||!link.connected||!input||!target)return;
  const folder=input.value.trim(),offset=fileOffset,epoch=connectionEpoch;
  const current=()=>page==='folder'&&link.connected&&connectionEpoch===epoch&&$('#file-path')===input&&$('#file-results')===target&&input.value.trim()===folder&&fileOffset===offset;
  const act=work=>{if(current())return runInteractive(async()=>{try{await work();}catch(error){if(current())throw error;}});};
  filePath=folder;
  const writable=folder==='/sdcard'||folder.startsWith('/sdcard/');
  for(const id of ['#file-upload','#file-mkdir']){const control=$(id);if(control)control.disabled=!writable;}
  const access=$('#file-access');if(access)access.textContent=writable?'MicroSD · read and write':'Internal assets · read-only';
  let entries,hasMore;
  try{({entries,hasMore}=await listPageInfo(link,folder,offset));}
  catch(error){
    if(!current())return;
    const hint=rfidFileListHint(folder,error);
    if(!hint)throw error;
    target.className='empty';target.textContent=hint;
    $('#file-previous').disabled=!filePages.length;
    $('#file-next').disabled=true;$('#file-next').onclick=null;
    throw Object.assign(new Error(hint,{cause:error}),{deviceStatus:error.deviceStatus});
  }
  if(!current())return;
  const table=document.createElement('table');table.className='file-list';table.innerHTML='<thead><tr><th>Name</th><th>Size</th><th>Action</th></tr></thead>';
  const body=document.createElement('tbody');table.append(body);
  for(const {name,size,directory} of entries){
    const row=document.createElement('tr'),cell=document.createElement('td'),sizeCell=document.createElement('td'),actions=document.createElement('td');
    const button=document.createElement('button');button.className='file-name';button.textContent=(directory?'▸ ':'')+name;
    const full=folder.replace(/\/$/,'')+'/'+name;
    button.onclick=()=>{if(!current())return;if(directory)return runInteractive(()=>{filePath=full;fileOffset=0;filePages=[];$('#file-path').value=full;return loadFiles();});return act(async()=>{
      const blob=await transfer(()=>downloadFile(link,full,size,(done,total)=>{if(current())transferProgress(done,total);},()=>cancelTransfer||!current()));
      if(!current())return;
      const url=URL.createObjectURL(blob),anchor=document.createElement('a');anchor.href=url;anchor.download=name;anchor.click();setTimeout(()=>URL.revokeObjectURL(url),1000);record(`Downloaded ${name}`);
    });};
    const rfid=!directory&&/\.(rfid|raw)$/i.test(name)&&rfidFileRequest(folder,name);
    if(rfid){
      const inspect=document.createElement('button');
      inspect.textContent=rfid.operation==='rawAnalyze'?'RAW statistics':'RFID info';
      inspect.onclick=()=>act(async()=>{
        if(!current()||target.firstElementChild!==table)return;
        await showRfidNative(link,{directory:folder,name});
        if(current()&&target.firstElementChild===table)inspect.focus({preventScroll:true});
      });
      actions.append(inspect);
    }
    const media=/\.(jpe?g|png|gif|mp3|wav|mp4|m4v|mov)$/i.test(name);
    const binary=media||rfid?.operation==='rawAnalyze'||name.startsWith('._')||/\.(pcap|pcapng|cap|bin|hb|elf|wad|gb|gbc|zip|gz|7z|pdf|ttf|otf)$/i.test(name);
    if(writable && !directory && !binary && size<=65536){
      const edit=document.createElement('button');edit.textContent='Edit text';
      edit.onclick=()=>act(async()=>{
        if(!current())return;
        const blob=await transfer(()=>downloadFile(link,full,size,(done,total)=>{if(current())transferProgress(done,total);},()=>cancelTransfer||!current()));
        if(!current())return;
        const bytes=new Uint8Array(await blob.arrayBuffer());
        if(!current())return;
        let text;try{text=new TextDecoder('utf-8',{fatal:true,ignoreBOM:true}).decode(bytes);}catch{throw new Error('This file is not UTF-8 text.');}
        if(text.includes('\0'))throw new Error('This file contains binary data.');
        if(current())showEditor(full,text);
      });actions.append(edit);
    }
    if(!directory && !binary){
      const preview=document.createElement('button');preview.textContent='View text';
      preview.onclick=()=>act(()=>previewTextFile(link,{path:full,size}));actions.append(preview);
    }
    if(!directory && /\.(jpe?g|png|gif)$/i.test(name)){
      const image=document.createElement('button');image.textContent='View image';
      image.onclick=()=>act(()=>showImagePreview(link,{name,path:full,size}));actions.append(image);
    }
    if(!directory && /\.(mp3|wav)$/i.test(name)){
      const play=document.createElement('button');play.textContent='Open in Player';
      play.onclick=()=>act(async()=>{
        await leavePage();if(!current())return;
        page='player';render();const selected=$('#player-file');
        selected.textContent=name;selected.dataset.path=full;await readPlayerStatus();
      });actions.append(play);
    }else if(!directory && /\.(mp4|m4v|mov)$/i.test(name)){
      const video=document.createElement('button');video.textContent='Video details';
      video.onclick=()=>act(()=>showVideoInfo(link,{name,path:full,size}));actions.append(video);
    }
    if(writable){
    const remove=document.createElement('button');remove.textContent='Delete';remove.onclick=()=>act(async()=>{if(!current())return;if(!await confirmAction(link,{title:'Delete file?',message:'Permanently delete '+full+'?',accept:'Delete'}))return;if(!current())return;await link.command(0,0x44,encode(full));if(!current())return;record('Deleted');notify('Deleted');await loadFiles();});actions.append(remove);
    }
    cell.append(button);sizeCell.textContent=directory?'Folder':size<1024?`${size} B`:`${(size/1024).toFixed(1)} KiB`;
    row.append(cell,sizeCell,actions);body.append(row);
  }
  target.className=$('#file-grid')?.checked?'file-grid':'';target.replaceChildren(table);
  if(!entries.length){target.className='empty'+($('#file-grid')?.checked?' file-grid':'');target.textContent=fileOffset?'No more files.':'This folder is empty.';}
  $('#file-previous').disabled=!filePages.length;$('#file-next').disabled=!hasMore;
  $('#file-next').onclick=()=>{if(!current()||!hasMore)return;return runInteractive(()=>{filePages.push(fileOffset);fileOffset+=entries.length;return loadFiles();});};
}
function showEditor(path,text){
  const dialog=document.createElement('dialog');dialog.className='editor-dialog';
  dialog.innerHTML='<div class="form"><h2>Text editor</h2><p class="muted" id="editor-name"></p><textarea aria-label="File contents" spellcheck="false"></textarea><p class="muted">UTF-8 · 64 KiB maximum · saving replaces the file. Cancelling a save can leave a partial file.</p><div class="toolbar"><button type="button" class="primary" id="editor-save">Save file</button><button type="button" id="editor-close">Close</button></div><p id="editor-status" role="status"></p></div>';
  const find=selector=>dialog.querySelector(selector);
  find('#editor-name').textContent=path;
  const input=find('textarea');input.value=text;
  const initial=input.value;
  const lineEnding=text.includes('\r\n')&&!/(?<!\r)\n|\r(?!\n)/.test(text)?'\r\n':text.includes('\r')&&!text.includes('\n')?'\r':'\n';
  let saving=false,closing=false;
  const close=()=>{closing=true;if(!saving)dialog.close();else{find('#editor-status').textContent='Cancelling after the pending block; written bytes remain on microSD.';find('#editor-close').disabled=true;}};
  const disconnected=()=>close();
  link.addEventListener('disconnected',disconnected);
  dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
  dialog.addEventListener('close',()=>{closing=true;link.removeEventListener('disconnected',disconnected);dialog.remove();});
  find('#editor-close').onclick=close;
  find('#editor-save').onclick=()=>run(async()=>{
    if(saving||closing||!link.connected)return;
    const content=input.value===initial?text:input.value.replace(/\r\n?/g,'\n').replace(/\n/g,lineEnding);
    const file=new Blob([content],{type:'text/plain;charset=utf-8'});
    if(file.size>65536){find('#editor-status').textContent='Text exceeds 64 KiB.';return;}
    if(!await confirmAction(link,{title:'Save edited file?',message:'Replace '+path+' with the edited text? Saving replaces its existing contents.',accept:'Save file'}))return;
    if(closing||!link.connected)return;
    saving=true;input.disabled=true;find('#editor-save').disabled=true;find('#editor-close').textContent='Cancel save & close';
    try{
      await uploadFile(link,path,file,(done,total)=>{if(!closing)find('#editor-status').textContent=`Saving ${done} / ${total} bytes…`;},()=>closing||!link.connected);
      if(closing)return;
      find('#editor-status').textContent='Saved to microSD';record('Text file saved');
      try{await loadFiles();}catch(error){if(!closing)find('#editor-status').textContent='Saved to microSD; folder refresh failed: '+error.message;}
    }catch(error){if(!closing)find('#editor-status').textContent='Save failed: '+error.message;}
    finally{saving=false;if(closing)dialog.close();else{input.disabled=false;find('#editor-save').disabled=!link.connected;find('#editor-close').textContent='Close';}}
  });
  document.body.append(dialog);dialog.showModal();input.focus();
}
const logLines=[];
const terminalLog=new TerminalLog(logLines);
link.addEventListener('disconnected',()=>terminalLog.endSession());
let terminalPaused=false;
function refreshTerminal(){
  const output=$('#console-output');
  if(!output||terminalPaused)return;
  const follow=output.scrollHeight-output.scrollTop-output.clientHeight<48;
  const position=output.scrollTop;
  output.textContent=logLines.join('\n');
  output.scrollTop=follow?output.scrollHeight:position;
}
link.addEventListener('log',event=>{
  const frame=event.detail;if(frame.payload.length<2)return;
  terminalLog.append(frame.payload);
  refreshTerminal();
});
function renderTerminal(){
  $('#content').innerHTML=panel('Device terminal','Commands and live logs from Highboy','<div class="toolbar"><button id="console-pause">Pause display</button><button id="console-latest">Follow latest</button><button id="console-clear">Clear display</button></div><pre class="console" id="console-output" tabindex="0" aria-label="Device console output"></pre><form id="console-form" class="toolbar"><input id="console-command" autocomplete="off" spellcheck="false" aria-label="Console command" placeholder="Enter a command, for example: battery"><button id="console-run" class="primary">Run command</button></form><p id="console-status" class="muted" role="status">Scroll up to read earlier output. Logs are limited to the latest 400 entries.</p>');
  const output=$('#console-output'),pause=$('#console-pause'),status=$('#console-status'),button=$('#console-run');
  output.textContent=logLines.join('\n');output.scrollTop=output.scrollHeight;
  pause.textContent=terminalPaused?'Resume display':'Pause display';
  pause.onclick=()=>{terminalPaused=!terminalPaused;pause.textContent=terminalPaused?'Resume display':'Pause display';refreshTerminal();};
  $('#console-latest').onclick=()=>{terminalPaused=false;pause.textContent='Pause display';output.scrollTop=output.scrollHeight;refreshTerminal();output.scrollTop=output.scrollHeight;};
  $('#console-clear').onclick=()=>{terminalLog.clear();output.textContent='';};
  $('#console-form').onsubmit=event=>{
    event.preventDefault();const input=$('#console-command'),submitted=input.value,line=submitted.trim(),epoch=connectionEpoch;
    if(line)return runInteractive(async()=>{
      button.disabled=true;status.textContent='Running command…';
      try{
        await link.command(0,0x47,encode(line));
        if(epoch===connectionEpoch&&link.connected&&$('#console-command')===input){
          status.textContent='Command completed. Output appears in the log above.';
          if(input.value===submitted)input.value='';
        }
      }catch(error){
        if(epoch===connectionEpoch&&$('#console-command')===input)status.textContent='Command failed: '+error.message;
        throw error;
      }finally{if($('#console-run')===button)button.disabled=!link.connected;}
    });
  };
}
const settingsQueue=new SettingsQueue({
 isBusy:()=>busy,
 send:async(section,data)=>{busy=true;try{await saveSettings(link,section,data);}finally{busy=false;}},
 onResult:(section,error)=>{
   if(error){notify(error.message,true);record(error.message);}
   if(page==='settings')$('#settings-status').textContent=settingsQueue.feedback(section,error);
 },
});
link.addEventListener('disconnected',()=>{
 settingsQueue.clear();
 if(page==='settings'){
  for(const input of $('#content').querySelectorAll('input,select'))input.disabled=true;
  $('#theme-apply').disabled=true;
  $('#settings-status').textContent='Disconnected. Reconnect to read settings; queued changes were discarded.';
 }
});
function renderSettings(){
  $('#content').innerHTML=`<div class="settings-grid">${panel('Interface','Persistent display preferences', '<div class="form"><label>Brightness <output id="brightness-value">—</output><select id="brightness" disabled><option value="" disabled selected>Connect to read</option><option value="20">20%</option><option value="40">40%</option><option value="60">60%</option><option value="80">80%</option><option value="100">100%</option></select></label><label>Orientation<select id="rotation" disabled><option value="" disabled selected>Connect to read</option><option value="1">Portrait</option><option value="2">Landscape</option></select></label><label>Screen off after<select id="screen-timeout" disabled><option value="" disabled selected>Connect to read</option><option value="15">15 seconds</option><option value="30">30 seconds</option><option value="60">1 minute</option><option value="300">5 minutes</option><option value="0">Never</option></select></label><label class="check"><input id="auto-dim" type="checkbox" disabled> Dim before screen off</label><label>Device theme<select id="theme-choice"><option value="">Choose a theme…</option></select></label><div class="toolbar"><button id="theme-browse">Browse SD themes</button><button id="wallpaper-open">Wallpaper</button><button id="theme-apply" disabled>Apply theme</button></div><small id="theme-status">Changes the Highboy display theme.</small></div>')}${panel('Sound & haptics','Device feedback','<div class="form"><label>Volume <output id="volume-value">—</output><input id="volume" type="range" min="0" max="100" disabled></label><label class="check"><input id="vibration" type="checkbox" disabled> Vibration</label><label>Vibration intensity <output id="haptic-intensity-value">—</output><input id="haptic-intensity" type="range" min="20" max="100" step="20" disabled></label><label class="check"><input id="ui-sound" type="checkbox" disabled> UI sounds</label><button id="speaker-test">Speaker test</button><button id="audio-spectrum">Audio spectrum</button><button id="mic-recorder">Microphone recorder</button><button id="motion-open">Motion / IMU</button></div>')}${panel('Notifications','Persistent status LED brightness','<div class="form"><label>LED brightness <output id="led-brightness-value">—</output><input id="led-brightness" type="range" min="0" max="100" disabled></label><label>Information / success<input id="led-info" type="color" disabled></label><label>Warning<input id="led-warning" type="color" disabled></label><label>Error<input id="led-error" type="color" disabled></label></div>')}${panel('Power & battery','Cached readings from Highboy', '<div class="toolbar"><button id="deep-sleep">Deep sleep…</button><button id="power-off">Power off…</button></div><label class="check"><input id="battery-saver" type="checkbox" disabled> Battery saver</label><p class="muted">Sleep eligibility is managed by Highboy. Companion keeps the active session awake.</p><dl id="battery-details" class="details"><div><dt>Status</dt><dd>Connect to read</dd></div></dl><div class="toolbar"><button id="charge-enable" disabled>Enable charging</button><button id="charge-pause" disabled>Pause charging</button><button id="power-supply">Supply details</button><button id="power-registers">Charger registers</button><button id="i2c-scan">I²C scan</button></div><p id="charge-request-status" role="status">Charging is controlled by the battery service.</p><label>Charge current limit<select id="charge-limit" disabled><option value="" disabled selected>Connect to read</option></select></label><p class="muted">Uses the same saved ceiling as Power on Highboy. Actual current depends on the source and charger protections.</p>')}${panel('Storage','microSD capacity and files','<div class="toolbar"><button id="storage-info">microSD information</button><button id="flash-info">Internal flash</button><button id="storage-test">Test read/write</button><button id="storage-eject">Eject microSD</button><button id="storage-remount">Remount microSD</button><button id="storage-format">Format microSD…</button><button data-page="folder">Browse files</button></div>')}${panel('WebUI account','Username and password stored in internal flash','<p class="muted">Independent of the microSD and the Companion BLE/USB pairing key.</p><button id="web-account">Change username or password</button>')}${panel('Connections','Radio and USB connections','<div class="toolbar"><button data-page="wifi">Wi-Fi</button><button data-page="bluetooth">Bluetooth</button><button id="usb-route">USB connection</button></div>')}${panel('System & firmware','Firmware updates', '<div class="toolbar"><button data-page="update">Update OTA →</button><button id="clock-open">Date & time</button><button id="c5-status">C5 status</button><button id="p4-restart">Restart P4</button><button id="identity-open">About Highboy</button></div>')}</div><p class="notice" id="settings-status">Connect Highboy to read settings.</p><button id="settings-retry" hidden>Retry reading settings</button>`;
  $('#web-account').onclick=()=>runInteractive(()=>showWebAccount(link));
  $('#usb-route').onclick=()=>runInteractive(()=>showUsbRoute(link));
  for(const [id,enabled] of [['charge-enable',true],['charge-pause',false]])$('#'+id).onclick=()=>runInteractive(async()=>{
    const status=$('#charge-request-status'),enable=$('#charge-enable'),pause=$('#charge-pause');enable.disabled=pause.disabled=true;
    status.textContent='Submitting charge request…';
    try{await requestCharging(link,enabled);if(status.isConnected&&link.connected)status.textContent=enabled?'Enable request accepted. Check the live charging status below.':'Pause request accepted. The battery service will apply it.';}
    catch(error){if(status.isConnected)status.textContent=error.message;throw error;}
    finally{if(link.connected&&status.isConnected)await readBattery();}
  });
  $('#storage-test').onclick=()=>runInteractive(()=>showStorageTest(link));
  $('#storage-info').onclick=()=>runInteractive(()=>showStorageInfo(link));
  $('#speaker-test').onclick=()=>runInteractive(()=>showSpeaker(link));
  $('#audio-spectrum').onclick=()=>runInteractive(()=>showAudioSpectrum(link));
  $('#mic-recorder').onclick=()=>runInteractive(()=>showRecorder(link));
  $('#motion-open').onclick=()=>runInteractive(()=>showMotion(link));
  $('#power-registers').onclick=()=>runInteractive(()=>showPowerRegisters(link));
  $('#power-supply').onclick=()=>runInteractive(()=>showSupply(link));
  $('#i2c-scan').onclick=()=>runInteractive(()=>showI2cScan(link));
  $('#storage-format').onclick=()=>runInteractive(()=>showStorageFormat(link));
  $('#storage-remount').onclick=()=>runInteractive(()=>showStorageRemount(link));
  $('#storage-eject').onclick=()=>runInteractive(()=>showStorageEject(link));
  $('#flash-info').onclick=()=>runInteractive(()=>showFlashInfo(link));
  $('#identity-open').onclick=()=>runInteractive(()=>showIdentity(link));
  $('#p4-restart').onclick=()=>runInteractive(()=>showRestart(link));
  $('#deep-sleep').onclick=()=>runInteractive(()=>showDeepSleep(link));
  $('#power-off').onclick=()=>runInteractive(()=>showPowerOff(link));
  $('#c5-status').onclick=()=>runInteractive(()=>showC5Status(link));
  $('#clock-open').onclick=()=>runInteractive(()=>showClock(link));
  $('#wallpaper-open').onclick=()=>runInteractive(()=>showWallpaper(link));
  const themeSelect=$('#theme-choice'),themeApply=$('#theme-apply'),themeStatus=$('#theme-status');
  for(const [name,label] of builtinThemes){const option=document.createElement('option');option.value=name;option.textContent=label;themeSelect.append(option);}
  themeSelect.onchange=()=>{themeApply.disabled=!themeSelect.value;};
  $('#theme-browse').onclick=()=>runInteractive(async()=>{
    const file=await pickFile(link,{title:'Choose a Highboy theme',root:'/sdcard/themes',extensions:['.conf','.json']});
    if(!file||!themeSelect.isConnected)return;
    const name=themeFromPath(file.path);
    if(![...themeSelect.options].some(option=>option.value===name)){const option=document.createElement('option');option.value=name;option.textContent=name+' · microSD';themeSelect.append(option);}
    themeSelect.value=name;themeApply.disabled=false;
  });
  themeApply.onclick=()=>runInteractive(async()=>{
    const name=themeSelect.value;themeStatus.textContent='Applying and saving theme…';
    try{await applyTheme(link,name);if(themeStatus.isConnected)themeStatus.textContent='Theme applied and saved: '+name+'.';}
    catch(error){if(themeStatus.isConnected)themeStatus.textContent=error.message;throw error;}
  });
  const statusElement=$('#settings-status');
  let display,sound,led,power,colors,chargeOptions,uiSound,hapticIntensity;
  const save=section=>{
    if(!link.connected||$('#settings-status')!==statusElement)return;
    const data=section===0?display:section===1?sound:section===4?power:section===5?colors:section===7?uiSound:section===9?hapticIntensity:led;if(!data)return;
    if(section===0){data[0]=Number($('#brightness').value);data[1]=Number($('#rotation').value);new DataView(data.buffer,data.byteOffset,5).setUint16(2,Number($('#screen-timeout').value),true);data[4]=$('#auto-dim').checked?1:0;}
    else if(section===1){data[0]=Number($('#volume').value);data[1]=$('#vibration').checked?1:0;}
    else if(section===5)data.set(encodeLEDColors(ledColorNames.map(name=>$('#led-'+name).value)));
    else if(section===9)data[0]=Number($('#haptic-intensity').value);
    else if(section===7)data[0]=$('#ui-sound').checked?1:0;
    else if(section===4)data[0]=$('#battery-saver').checked?1:0;
    else data[0]=Number($('#led-brightness').value);
    settingsQueue.put(section,data);$('#settings-status').textContent=settingsQueue.feedback();
  };
  for(const id of ['brightness','rotation','screen-timeout','auto-dim'])$('#'+id).onchange=()=>save(0);
  for(const id of ['volume','vibration'])$('#'+id).onchange=()=>save(1);
  $('#led-brightness').onchange=()=>save(3);
  $('#battery-saver').onchange=()=>save(4);
  $('#ui-sound').onchange=()=>save(7);
  $('#haptic-intensity').onchange=()=>save(9);
  $('#charge-limit').onchange=()=>{if(!chargeOptions||!link.connected||$('#settings-status')!==statusElement)return;settingsQueue.put(6,encodeChargeLimit(Number($('#charge-limit').value),chargeOptions));$('#settings-status').textContent=settingsQueue.feedback();};
  for(const name of ledColorNames)$('#led-'+name).onchange=()=>save(5);
  for(const id of ['brightness','volume','led-brightness','haptic-intensity'])$('#'+id).oninput=()=>{$('#'+id+'-value').textContent=$('#'+id).value+'%';};
  const load=()=>{
    if(!link.connected || $('#settings-status')!==statusElement)return;
    if(busy){setTimeout(load,100);return;}
    void run(async()=>{
    const current=()=>link.connected&&$('#settings-status')===statusElement;
    const retry=$('#settings-retry');retry.hidden=true;
    statusElement.textContent='Reading Highboy settings…';
    try{
    const replies=[];
    for(const section of [0,1,3,4,5,7,9,6]){
      const reply=await link.command(0,0x4b,Uint8Array.of(section));
      if(!current())return;
      replies.push(reply);
    }
    [display,sound,led,power,colors,uiSound,hapticIntensity]=replies;
    if(uiSound.length!==1||uiSound[0]>1)throw new Error('Invalid UI sounds response.');
    if(hapticIntensity.length!==1||hapticIntensity[0]<20||hapticIntensity[0]>100)throw new Error('Invalid vibration intensity response.');
    const colorValues=parseLEDColors(colors);
    const charge=parseChargeLimits(replies[7]);
    if(![display,sound,led,power].every(value=>value instanceof Uint8Array)||display.length!==5||sound.length!==2||led.length!==1||power.length!==1||power[0]>1)throw new Error('Invalid settings response.');
    if(display[0]>100||![1,2].includes(display[1])||display[4]>1||sound[0]>100||sound[1]>1||led[0]>100)throw new Error('Invalid settings values.');
    if($('#settings-status')!==statusElement)return;
    const brightnessSelect=$('#brightness');
    if(!Array.from(brightnessSelect.options).some(option=>option.value!==''&&Number(option.value)===display[0])){const option=document.createElement('option');option.value=display[0];option.textContent=display[0]+'% · saved value';brightnessSelect.append(option);}
    brightnessSelect.value=display[0];$('#brightness-value').textContent=display[0]+'%';$('#rotation').value=display[1];
    const seconds=new DataView(display.buffer,display.byteOffset,5).getUint16(2,true),select=$('#screen-timeout');
    if(!Array.from(select.options).some(option=>option.value!==''&&Number(option.value)===seconds)){const option=document.createElement('option');option.value=seconds;option.textContent=seconds+' seconds';select.append(option);}select.value=seconds;
    $('#led-brightness').value=led[0];$('#led-brightness-value').textContent=led[0]+'%';
    ledColorNames.forEach((name,index)=>{$('#led-'+name).value=colorValues[index];});
    $('#battery-saver').checked=!!power[0];
    $('#ui-sound').checked=!!uiSound[0];
    $('#haptic-intensity').value=hapticIntensity[0];$('#haptic-intensity-value').textContent=hapticIntensity[0]+'%';
    chargeOptions=charge.options;const chargeSelect=$('#charge-limit');chargeSelect.replaceChildren();
    for(const value of chargeOptions){const option=document.createElement('option');option.value=value;option.textContent=`${value} mA`;chargeSelect.append(option);}chargeSelect.value=charge.selected;
    $('#auto-dim').checked=!!display[4];$('#volume').value=sound[0];$('#volume-value').textContent=sound[0]+'%';$('#vibration').checked=!!sound[1];
    for(const input of $('#content').querySelectorAll('input,select'))input.disabled=false;
    if(!settingsQueue.sending&&!settingsQueue.pending.size)settingsQueue.failures.clear();
    $('#settings-status').textContent=settingsQueue.sending||settingsQueue.pending.size?settingsQueue.feedback():'Changes are applied automatically. Dimming does not change the selected brightness.';
    await readBattery();
    }catch(error){if(current()){statusElement.textContent='Could not read settings: '+error.message;retry.hidden=false;}throw error;}
    });
  };
  $('#settings-retry').onclick=load;
  load();
}
async function readBattery(){
 const list=$('#battery-details');if(!list||!link.connected)return;
 const current=()=>link.connected&&list===$('#battery-details');
 const enableControl=$('#charge-enable'),pauseControl=$('#charge-pause');if(enableControl&&pauseControl)enableControl.disabled=pauseControl.disabled=true;
 let data;
 try{
  const reply=await link.command(0,0x65);if(!current())return;
  data=parseBattery(reply);
 }catch(error){
  if(current()){
   const row=document.createElement('div'),label=document.createElement('dt'),value=document.createElement('dd');
   label.textContent='Status';value.textContent='Battery reading unavailable: '+error.message;
   row.append(label,value);list.replaceChildren(row);
  }
  throw error;
 }
 const enable=$('#charge-enable'),pause=$('#charge-pause');if(enable&&pause){enable.disabled=!link.connected||!data.valid||data.requested;pause.disabled=!link.connected||!data.valid||!data.requested;}
 const rows=[['Status',data.status||'Unavailable'],['Charge request',data.requested?'Enabled':'Disabled'],
  ['Battery level',data.soc===null?'Unknown':`${data.soc}%${data.estimated?' · voltage estimate':''}`],
  ['Battery voltage',data.voltage===null?'Unavailable':`${(data.voltage/1000).toFixed(3)} V`],
  ['Battery current',data.current===null?'Unavailable':`${data.current} mA`],
  ['Selected charge limit',`${data.selected} mA`],['Effective charge target',`${data.effective} mA`],
  ['Reading age',data.age===0xffffffff?'Unknown':`${(data.age/1000).toFixed(1)} s${data.valid?'':' · unavailable / stale'}`]];
 list.replaceChildren();for(const [label,value] of rows){const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=label;dd.textContent=value;row.append(dt,dd);list.append(row);}
}
function renderHID(){
  $('#content').innerHTML=panel('HID','Input devices',`<div class="actions">${action('usb','badusb','BadUSB')}<button id="authenticator-open">Authentication</button></div>`);
  const epoch=connectionEpoch,button=$('#authenticator-open');
  const current=()=>link.connected&&connectionEpoch===epoch&&$('#authenticator-open')===button;
  button.onclick=()=>runInteractive(async()=>{
    while(current()){
      if(await showAuthenticator(link)!=='time'||!current())return;
      await showClock(link);
    }
  });
}
function renderBadUSB(){
  let selectedFile=null;
  $('#content').innerHTML=panel('BadUSB','Run an existing DuckyScript from your Highboy',`<div class="toolbar"><button data-page="usb">← HID</button></div><form id="script-form" class="form"><label>DuckyScript<input id="script-path" readonly placeholder="Choose a file from Highboy"></label><div class="toolbar"><button type="button" id="badusb-pick">Browse scripts</button><button type="button" id="badusb-review" disabled>Review script</button></div><label>Output<select id="script-output"><option value="0">USB HID</option><option value="1">Bluetooth HID</option></select></label><label>Keyboard layout<select id="script-layout">${keyboardLayouts.map(([id,name])=>`<option value="${id}">${name}</option>`).join('')}</select></label><p class="muted">The script types on the computer paired or connected to Highboy. Review the selected script here before running it.</p><div class="toolbar"><button class="primary" type="submit">Run script</button><button type="button" id="script-stop">Stop script</button><button type="button" id="script-refresh">Refresh status</button><button type="button" id="mouse-open">Remote mouse</button></div><p id="script-status" role="status">Ready</p></form>`);
  const form=$('#script-form'),epoch=connectionEpoch;
  const current=()=>link.connected&&connectionEpoch===epoch&&page==='badusb'&&$('#script-form')===form;
  $('#badusb-pick').onclick=()=>run(async()=>{if(!current())return;const file=await pickFile(link,{title:'Choose DuckyScript',root:'/sdcard',extensions:['.txt'],sources:[{root:'/sdcard',label:'microSD'},{root:'/assets/storage/bad_usb_scripts',label:'Built-in scripts'}]});if(file&&current()){selectedFile=file;$('#script-path').value=file.path;$('#badusb-review').disabled=false;}});
  $('#badusb-review').onclick=()=>run(async()=>{if(current()&&selectedFile)await previewTextFile(link,selectedFile);});
  $('#script-form').onsubmit=event=>{event.preventDefault();void run(async()=>{
    if(!current())return;
    const path=$('#script-path').value.trim();if(!path.startsWith('/sdcard/')&&!path.startsWith('/assets/'))throw new Error('Choose a script in /sdcard/ or /assets/.');
    const payload=encodeBadUSBRun(path,Number($('#script-output').value),Number($('#script-layout').value));
    if(!current()||!await confirmAction(link,{title:'Run DuckyScript?',message:'Run this script on the connected or paired computer?',accept:'Run script'})||!current())return;
    await link.command(12,0x13,payload);if(current())await readScriptStatus();
  });};
  $('#mouse-open').onclick=()=>run(async()=>{if(!current())return;await showMouse(link,Number($('#script-output').value));if(current())await readScriptStatus();});
  $('#script-stop').onclick=()=>run(async()=>{if(!current())return;await link.command(12,0x11);if(current())await readScriptStatus();});
  $('#script-refresh').onclick=()=>run(async()=>{if(current())await readScriptStatus();});
  if(link.connected)void run(readScriptStatus);
}
async function readScriptStatus(){
  const status=$('#script-status'),form=$('#script-form'),epoch=connectionEpoch;
  const current=()=>link.connected&&page==='badusb'&&connectionEpoch===epoch&&$('#script-status')===status&&$('#script-form')===form;
  if(!status||!form||!current())return;
  let data;try{data=await link.command(12,0x12);}catch(error){if(current())throw error;return;}
  if(!current())return;
  if(data.length!==1&&data.length!==6)throw new Error('Invalid script status.');
  const error=data.length===6?new DataView(data.buffer,data.byteOffset,6).getUint32(1,true):0;
  $('#script-status').textContent=data[0]?'Active · waiting for HID connection, executing or stopping':error?`Stopped with error 0x${error.toString(16).padStart(4,'0')}`:data[5]?'Script stopped':'Idle';
  $('#script-form button[type="submit"]').disabled=!!data[0];$('#script-stop').disabled=!data[0];
}

let heldTX=null;let activeRadio=null;let isIrCapturing=false;const radioEvents=[];const captures=[];let lastIRFrame=null,lastIRRaw=null;let spectrumView=null;
globalThis.matchMedia?.('(prefers-color-scheme:light)').addEventListener('change',()=>spectrumView?.redraw());
function radioResult(text){radioEvents.unshift(text);radioEvents.splice(40);const output=$('#radio-output');if(output)output.textContent=radioEvents.join('\n\n');}
async function stopRadio(){
 const operation=activeRadio,epoch=connectionEpoch,origin=page;
 if(!operation||!link.connected)return;
 if(operation[0]===8)isIrCapturing=false;
 await link.command(...operation);
 if(epoch!==connectionEpoch||page!==origin||!link.connected||activeRadio!==operation)return;
 activeRadio=null;radioResult('Radio operation stopped.');
}
function renderRadioTools(){
  const bodies={
    nfc:panel('Read NFC','Identify a card using the built-in reader',`<div class="form"><label>Technology<select id="nfc-tech"><option value="0">ISO 14443 A</option><option value="1">ISO 14443 B</option><option value="2">FeliCa</option><option value="3">ISO 15693</option></select></label><button class="primary" id="nfc-read">Read card</button></div>`),
    rfid:panel('Read LF RFID','125 kHz · EM4100 / EM4102','<button class="primary" id="lf-read">Read tag</button>'),
    infrared:panel('Read infrared','Point your remote at Highboy and press a button','<label>Capture format<select id="ir-mode"><option value="1">Decoded signals</option><option value="2">RAW · one signal</option></select></label><p class="notice">RAW keeps pulse timings. The receiver does not measure carrier frequency; 38 kHz is assumed.</p><div class="toolbar"><button class="primary" id="ir-read">Start capture</button><button id="ir-repeat">Send capture</button><button id="ir-save">Save capture</button></div><p id="ir-save-status" role="status">Capture a signal to save it.</p>')+panel('Remote library','Choose an .ir file and press one of its remote buttons','<button id="ir-browse">Browse remotes</button><p class="notice" id="ir-library-name">No remote selected</p><div id="ir-buttons" class="actions"></div><div class="toolbar"><button id="ir-previous" disabled>← Previous</button><button id="ir-next" disabled>Next →</button></div>'),
    subghz:panel('Radio configuration','Choose a carrier from the same catalog as Highboy',`<div class="form"><div class="frequency-dial"><output id="frequency-value">433.92 <small>MHz</small></output><div class="frequency-ticks" aria-hidden="true"></div><input id="frequency-index" type="range" min="0" max="${frequencies.length-1}" value="${frequencies.indexOf(433920000)}" aria-label="Frequency"><select id="subghz-frequency" aria-label="Frequency presets">${frequencies.map(hz=>`<option value="${hz}" ${hz===433920000?'selected':''}>${hz/1000000} MHz</option>`).join('')}</select></div><label>Modulation<select id="subghz-preset">${presets.map(([id,name])=>`<option value="${id}" ${id===2?'selected':''}>${name}</option>`).join('')}</select></label><label>Capture mode<select id="subghz-mode"><option value="0">Read</option><option value="1">Read RAW</option><option value="2">Read continuous</option></select></label><label class="check"><input type="checkbox" id="subghz-hopping"> Frequency hopping</label><div class="toolbar"><button class="primary" id="subghz-read">Start capture</button><button id="subghz-finish">Finish capture</button></div></div>`)+panel('Saved signals','The file supplies its frequency, preset and protocol',`<div class="selected-file"><span id="subghz-file">No signal selected</span><button id="subghz-browse">Browse signals</button></div><div class="toolbar"><button id="subghz-info" disabled>Signal details</button><button class="primary" id="subghz-send" disabled>Send signal</button><button id="subghz-hold" disabled>Hold to transmit</button><button id="subghz-tx-stop">Stop transmission</button><button id="subghz-delete" disabled>Delete signal</button></div>`)
  };
  $('#content').innerHTML=`<div class="workspace"><div class="tool-controls">${bodies[page]}</div>${panel('Captured data','Results from this session', '<div class="toolbar"><button id="radio-stop">Stop capture</button><button id="radio-clear">Clear</button></div><div id="capture-list"></div><div id="capture-detail"></div><pre class="console" id="radio-output"></pre>')}</div>`;
  if(page==='subghz'){
    document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Frequency analyzer','Spectrum and waterfall · live CC1101 sweeps','<label>Span<select id="spectrum-span"><option value="500000">500 kHz</option><option value="1000000">1 MHz</option><option value="2000000" selected>2 MHz</option><option value="5000000">5 MHz</option><option value="10000000">10 MHz</option><option value="20000000">20 MHz</option></select></label><div class="toolbar"><button id="spectrum-start">Start analyzer</button><button id="spectrum-stop">Stop analyzer</button></div><p class="notice">Uses the frequency and modulation selected above. The colored scale runs from −110 to −30 dBm.</p>'));
    $('#capture-detail').insertAdjacentHTML('afterend','<section id="spectrum-view" hidden><canvas id="spectrum-trace" aria-label="Received signal strength by frequency"></canvas><canvas id="spectrum-waterfall" aria-label="Spectrum history, newest sweep at the top"></canvas><p id="spectrum-status" role="status"></p></section>');
    spectrumView=new SpectrumView($('#spectrum-trace'),$('#spectrum-waterfall'),$('#spectrum-status'));
    const analyzer=spectrumView,analyzerPanel=$('#spectrum-view'),analyzerEpoch=connectionEpoch;
    const analyzerCurrent=()=>link.connected&&page==='subghz'&&connectionEpoch===analyzerEpoch&&spectrumView===analyzer&&analyzerPanel===$('#spectrum-view');
    $('#spectrum-start').onclick=()=>run(async()=>{
      if(!analyzerCurrent())return;
      const data=new Uint8Array(9),view=new DataView(data.buffer);
      view.setUint32(0,Number($('#subghz-frequency').value),true);view.setUint32(4,Number($('#spectrum-span').value),true);data[8]=0;
      await stopRadio();if(!analyzerCurrent())return;
      await link.command(spectrumCommands.category,spectrumCommands.start,data);
      if(!analyzerCurrent())return;
      activeRadio=[spectrumCommands.category,spectrumCommands.stop];analyzerPanel.hidden=false;analyzer.reset();
    });
    $('#spectrum-stop').onclick=()=>run(()=>analyzerCurrent()?stopRadio():undefined);
    document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('RF Audio','Receive digital audio clips at 433.92 MHz','<p class="notice">FAST live playback or VERIFIED receive/check/play, using the Highboy speaker.</p><button id="rf-audio-open">Open RF Audio</button>'));
    $('#rf-audio-open').onclick=()=>run(async()=>{await stopRadio();await showRfAudio(link);});
    document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Modem & receiver','Shared with Radio Config on Highboy · kept for this boot',`<p id="subghz-config-status" role="status">Connect Highboy to read current radio settings.</p>${['Bandwidth','Data rate','FSK deviation','LNA gain limit','DVGA gain limit'].map((label,index)=>`<div class="node-entry node-controls"><strong>${label}</strong><output id="subghz-field-${index}">—</output><button id="subghz-down-${index}" disabled aria-label="Decrease ${label}">−</button><button id="subghz-up-${index}" disabled aria-label="Increase ${label}">+</button></div>`).join('')}<div class="toolbar"><button id="subghz-reset" disabled>Reset preset</button><button id="subghz-config-refresh">Read settings</button></div><label class="check"><input id="subghz-gate" type="checkbox" disabled> RAW RSSI gate</label><label>Minimum signal (dBm)<input id="subghz-threshold" type="number" min="-120" max="-20" step="1" value="-90" disabled></label>`));

    renderCaptures();
    $('#subghz-finish').onclick=()=>run(()=>link.command(9,0x0e));
    $('#subghz-tx-stop').onclick=()=>{if(heldTX?.pending)heldTX.release();else void run(()=>link.command(9,0x0f));};
    bindSubGHzHold();
    const select=$('#subghz-frequency'),slider=$('#frequency-index');
    const sync=()=>{$('#frequency-value').textContent=`${Number(select.value)/1000000} MHz`;slider.value=frequencies.indexOf(Number(select.value));};
    select.onchange=()=>{sync();void run(()=>saveSubGHzSettings(encodeSubGHzFrequency(Number(select.value))));};
    slider.oninput=()=>{select.value=frequencies[Number(slider.value)];sync();};
    slider.onchange=select.onchange;
    $('#subghz-hopping').onchange=()=>run(()=>saveSubGHzSettings(encodeSubGHzFrequency($('#subghz-hopping').checked?0:Number(select.value))));
    $('#subghz-preset').onchange=()=>run(()=>saveSubGHzSettings(Uint8Array.of(1,Number($('#subghz-preset').value))));
    for(let index=0;index<5;index++)for(const [direction,code] of [['down',0],['up',1]])$('#subghz-'+direction+'-'+index).onclick=()=>run(()=>saveSubGHzSettings(Uint8Array.of(2,index,code)));
    $('#subghz-reset').onclick=()=>run(()=>saveSubGHzSettings(Uint8Array.of(3)));
    $('#subghz-config-refresh').onclick=()=>run(loadSubGHzSettings);
    $('#subghz-delete').onclick=()=>run(deleteSelectedSubGHz);
    const thresholdChange=()=>run(()=>saveSubGHzSettings(encodeSubGHzThreshold($('#subghz-gate').checked?Number($('#subghz-threshold').value):-127)));
    $('#subghz-gate').onchange=thresholdChange;$('#subghz-threshold').onchange=thresholdChange;
    for(const id of ['subghz-read','spectrum-start','subghz-preset','subghz-frequency','frequency-index','subghz-hopping'])$('#'+id).disabled=true;
    if(link.connected)void run(loadSubGHzSettings);
    let selectedSignal=null;
    $('#subghz-info').onclick=()=>run(()=>selectedSignal&&showSignalInfo(link,selectedSignal));
    $('#subghz-browse').onclick=()=>run(async()=>{const file=await pickFile(link,{title:'Choose a Sub-GHz signal',root:'/sdcard/subghz',extensions:['.sub'],unavailable:savedSignalUnavailable});if(!file)return;encodeSavedSignal(file);selectedSignal=file;$('#subghz-info').disabled=false;$('#subghz-file').textContent=file.name;$('#subghz-file').dataset.name=file.name;$('#subghz-send').disabled=false;$('#subghz-hold').disabled=false;$('#subghz-delete').disabled=false;});
  }
  if(page==='infrared')bindInfrared();
  $('#radio-output').textContent=radioEvents.join('\n\n');
  $('#radio-stop').onclick=()=>run(stopRadio);
  $('#radio-clear').onclick=()=>{radioEvents.length=0;$('#radio-output').textContent='';const details=$('#tag-details');if(details)renderTag(details,null);};
  if(page==='nfc'||page==='rfid'){
    const category=page==='nfc'?0x12:0x13;
    let capturedTag=null;
    $('#radio-stop').hidden=true;
    $('#capture-detail').insertAdjacentHTML('beforeend','<div id="tag-details"></div>');
    document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('RF frontend','NFC and LF RFID use separate coils. Only one can run at a time.','<div class="toolbar"><button id="rf-status">Check status</button><button id="rf-recover">Retry cleanup</button></div><p id="rf-state" role="status">Field ownership follows the active NFC or RFID operation.</p>'));
    if(page==='nfc'){
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('NFC configuration','RF field, poll timing and hardware diagnostics','<button id="nfc-config">Configure NFC</button>'));
      $('#nfc-config').onclick=()=>runInteractive(()=>showNfcConfig(link));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Key dictionary','Browse merged MIFARE Classic keys and add your own','<button id="nfc-dictionary">Open dictionary</button>'));
      $('#nfc-dictionary').onclick=()=>runInteractive(()=>showNfcDictionary(link));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Share via NFC','Send a text or URI NDEF message to an NFC-DEP peer','<button id="nfc-p2p">Open P2P transfer</button>'));
      $('#nfc-p2p').onclick=()=>runInteractive(()=>showNfcP2p(link));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Classic 1K','Authenticated block inspection','<p class="notice">Read a selected block with your Key A and inspect its bytes.</p><div class="toolbar"><button id="nfc-classic">Inspect blocks</button><button id="nfc-classic-write">Write dump / NDEF text</button></div>'));
      $('#nfc-classic').onclick=()=>runInteractive(()=>showClassicReader(link));
      $('#nfc-classic-write').onclick=()=>runInteractive(()=>showNfcProtocol(link,false,null,true));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Protocol readers','Read tag data with the native NFC services','<p class="notice">Ultralight / NTAG, NDEF, NFC-V, FeliCa, DESFire, ST25TB, SLIX, NTAG4xx, Texkom and MIFARE Plus.</p><button id="nfc-protocol">Read tag data</button><button id="nfc-create-t4">Create Type 4 application</button>'));
      $('#nfc-protocol').onclick=()=>runInteractive(()=>showNfcProtocol(link));
      $('#nfc-create-t4').onclick=()=>runInteractive(()=>showNfcCreate(link));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('APDU workbench','ISO-DEP commands, responses and session diagnostics','<p class="notice">Connect a card, send hexadecimal commands and inspect status words, timing and exchange history.</p><button id="nfc-apdu">Open workbench</button>'));
      $('#nfc-apdu').onclick=()=>runInteractive(()=>showNfcApdu(link));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Bank-card inspector','Read-only EMV applications and records','<p class="notice">Inspect your contactless card or open a saved profile from microSD.</p><button id="nfc-emv">Inspect card</button>'));
      $('#nfc-emv').onclick=()=>runInteractive(()=>showNfcEmv(link));
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Saved captures','NFC archives on your microSD','<p class="notice">Inspect the original capture files and their card identity.</p><div class="toolbar"><button id="nfc-archives">Browse NFC captures</button><button id="nfc-library">Saved card library</button><button id="nfc-load-profile">Load saved profile</button></div>'));
      $('#nfc-load-profile').onclick=()=>runInteractive(()=>showNfcProtocol(link,true));
      $('#nfc-library').onclick=()=>runInteractive(()=>showNFCLibrary(link));
      $('#nfc-archives').onclick=()=>runInteractive(async()=>{const file=await pickFile(link,{title:'Choose an NFC capture',root:'/sdcard/nfc/dumps',extensions:['.nfc']});if(file)await showNFCArchive(link,file);});
    }
    if(page==='rfid'){
      document.querySelector('.tool-controls').insertAdjacentHTML('afterbegin',panel('LF RFID workbench','Native protocol catalog · read, emulate, write and microSD files','<button class="primary" id="rfid-native">Open RFID workbench</button>'));
      $('#rfid-native').onclick=()=>runInteractive(()=>showRfidNative(link));
    }
    const rfState=$('#rf-state'),rfEpoch=connectionEpoch,rfPage=page;
    const rfCurrent=()=>link.connected&&connectionEpoch===rfEpoch&&page===rfPage&&$('#rf-state')===rfState;
    const status=async()=>{if(!rfCurrent())return;const data=await link.command(category,3);if(!rfCurrent())return;const result=parseAntennaStatus(data);rfState.textContent=`${result.stage} · ${result.pending?'Cleanup pending; retry cleanup before another read':'No cleanup pending'}`;};
    if(category===0x13){
      document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Legacy session library','Compatibility records · cleared at reboot; use the workbench for microSD files','<div class="form"><label>Tag name<input id="rfid-name" maxlength="23" placeholder="My tag"></label><button id="rfid-save-read" disabled>Save captured tag</button><label>Protocol<select id="rfid-proto"><option>EM4100</option><option>HIDProx</option><option>Indala</option><option>T5577</option></select></label><label>Manual identifier<input id="rfid-uid" maxlength="23" placeholder="Hexadecimal identifier"></label><label>Format<select id="rfid-bits"><option>44-bit</option><option selected>64-bit</option><option>128-bit</option></select></label><button id="rfid-add">Add manual tag</button><button id="rfid-refresh">Refresh library</button><div id="rfid-library" class="actions"></div><p id="rfid-library-state" role="status">Refresh to read tags from Highboy.</p></div>'));
      const library=$('#rfid-library');
      const libraryCurrent=()=>rfCurrent()&&$('#rfid-library')===library;
      const loadLibrary=async()=>{if(!libraryCurrent())return;const data=await link.command(0x13,0x10);if(!libraryCurrent())return;const cards=parseTagLibrary(data);const list=library;list.replaceChildren();$('#rfid-library-state').textContent=`${cards.length}/16 tags · session only`;for(const card of cards){const button=document.createElement('button');button.textContent=card.name;button.title=`${card.proto} · ${card.uid}`;button.onclick=()=>{if(!libraryCurrent())return;renderTag($('#tag-details'),[['Name',card.name],['Protocol',card.proto],['Identifier',card.uid],['Format',card.bits]]);const remove=document.createElement('button');remove.textContent='Delete session tag';remove.onclick=()=>runInteractive(async()=>{if(!libraryCurrent())return;if(!await confirmAction(link,{title:'Delete session tag?',message:`Delete ${card.name} from the session library?`,accept:'Delete tag'}))return;if(!libraryCurrent()||!Array.from(list.children).includes(button))return;await link.command(0x13,0x12,encodeTagID(card.id));if(!libraryCurrent())return;renderTag($('#tag-details'),null);await loadLibrary();});$('#tag-details').append(remove);};list.append(button);}};
      const save=async card=>{if(!libraryCurrent())return;const result=await link.command(0x13,0x11,encodeTagRecord(card));if(!libraryCurrent())return;if(result.length!==4||new DataView(result.buffer,result.byteOffset,result.byteLength).getUint32(0,true)===0)throw new Error('Invalid saved tag response.');notify('Tag saved for this boot session.');await loadLibrary();};
      $('#rfid-refresh').onclick=()=>runInteractive(loadLibrary);
      $('#rfid-save-read').onclick=()=>runInteractive(async()=>{if(!capturedTag)throw new Error('Read a tag first.');await save({...capturedTag,name:$('#rfid-name').value.trim()});});
      $('#rfid-add').onclick=()=>runInteractive(async()=>{const uid=$('#rfid-uid').value.trim().toUpperCase();if(!/^[0-9A-F ]{1,23}$/.test(uid))throw new Error('Enter a hexadecimal identifier.');await save({name:$('#rfid-name').value.trim(),proto:$('#rfid-proto').value,uid,bits:$('#rfid-bits').value+'  |  Read-only'});});
    }
    $('#rf-status').onclick=()=>runInteractive(status);
    $('#rf-recover').onclick=()=>runInteractive(async()=>{if(!rfCurrent())return;await link.command(category,2);await status();});
    $(page==='nfc'?'#nfc-read':'#lf-read').onclick=()=>runInteractive(async()=>{
      if(!rfCurrent())return;await stopRadio();if(!rfCurrent())return;renderTag($('#tag-details'),null);capturedTag=null;if(category===0x13)$('#rfid-save-read').disabled=true;
      const request=category===0x12?Uint8Array.of(Number($('#nfc-tech').value)):Uint8Array.of(244,1);
      $('#rf-state').textContent='Reading; hold the tag near the antenna.';
      try{const data=await link.command(category,category===0x12?0x06:1,request);if(!rfCurrent())return;const identification=category===0x12?parseIdentifiedNFC(data):null;const rows=category===0x12?identification?.rows:parseTag(category,data);renderTag($('#tag-details'),rows);if(identification){const save=document.createElement('button');save.className='primary';save.textContent='Save identification';save.onclick=()=>runInteractive(async()=>{if(!rfCurrent())return;save.disabled=true;try{await showNFCIdentificationSave(link,identification);}finally{if(rfCurrent())save.disabled=false;}});$('#tag-details').append(save);}if(rows&&category===0x13){capturedTag={proto:'EM4100',uid:Object.fromEntries(rows).Identifier,bits:'64-bit  |  parity OK'};$('#rfid-save-read').disabled=false;}radioResult(rows?'Tag identified. Details shown above.':'No tag detected.');$('#rf-state').textContent='Read finished; field released.';}
      catch(error){if(!rfCurrent())return;rfState.textContent='Read failed. Check antenna status; retry cleanup if pending.';throw error;}
    });
  }
  if($('#subghz-read')){
    const button=$('#subghz-read'),epoch=connectionEpoch,origin=page;
    const current=()=>link.connected&&connectionEpoch===epoch&&page===origin&&button===$('#subghz-read');
    button.onclick=()=>run(async()=>{
      if(!current())return;
      const mode=Number($('#subghz-mode').value),hopping=$('#subghz-hopping').checked,frequency=$('#frequency-value').textContent;
      if(mode===1&&hopping)throw new Error('RAW requires a fixed frequency.');
      await stopRadio();if(!current())return;
      const operation=[9,3];activeRadio=operation;
      try{await link.command(9,1,Uint8Array.of(mode));}
      catch(error){if(!current()||activeRadio!==operation)return;throw error;}
      if(current()&&activeRadio===operation)radioResult(hopping?'Listening with frequency hopping':'Listening at '+frequency);
    });
  }
  if($('#subghz-send')){
    const button=$('#subghz-send'),epoch=connectionEpoch,origin=page;
    const current=()=>link.connected&&connectionEpoch===epoch&&page===origin&&button===$('#subghz-send');
    button.onclick=()=>run(async()=>{
      if(!current())return;
      const name=$('#subghz-file').dataset.name;
      const payload=encodeSavedSignal({name,path:'/sdcard/subghz/'+name});
      await stopRadio();if(!current())return;
      try{await link.command(9,5,payload);}
      catch(error){if(!current())return;throw error;}
      if(current())radioResult(`Queued ${name}`);
    });
  }
  if($('#ir-read')){
    const button=$('#ir-read'),epoch=connectionEpoch,origin=page;
    const current=()=>link.connected&&connectionEpoch===epoch&&page===origin&&button===$('#ir-read');
    button.onclick=()=>run(async()=>{
      if(!current())return;
      const mode=Number($('#ir-mode').value);
      await stopRadio();if(!current())return;
      lastIRFrame=null;lastIRRaw=null;$('#ir-repeat').disabled=true;$('#ir-save').disabled=true;
      const operation=[8,4];activeRadio=operation;isIrCapturing=true;
      try{await link.command(8,3,Uint8Array.of(mode));}
      catch(error){if(!current()||activeRadio!==operation)return;isIrCapturing=false;throw error;}
      if(current()&&activeRadio===operation)radioResult('Listening for infrared signals.');
    });
  }

}
async function readAnalyzerStatus(){
 if(activeRadio?.[0]!==spectrumCommands.category||activeRadio?.[1]!==spectrumCommands.stop)return;
 const operation=activeRadio,epoch=connectionEpoch,panel=$('#spectrum-status');
 const current=()=>link.connected&&page==='subghz'&&epoch===connectionEpoch&&panel===$('#spectrum-status')&&activeRadio===operation;
 if(!current())return;
 const status=parseSpectrumStatus(await link.command(spectrumCommands.category,spectrumCommands.status));
 if(!current())return;
 if(!status.error&&status.polling)return;
 const message=status.error?`Radio read failed (0x${(status.error>>>0).toString(16)}). Restart the analyzer to retry.`:'Analyzer stopped.';
 panel.textContent=message;
 await stopRadio();
 if(link.connected&&page==='subghz'&&epoch===connectionEpoch&&panel===$('#spectrum-status')&&activeRadio===null)radioResult(message);
}
async function deleteSelectedSubGHz(){
 const selected=$('#subghz-file'),name=selected.dataset.name,epoch=connectionEpoch;
 const current=()=>page==='subghz'&&link.connected&&epoch===connectionEpoch&&selected===$('#subghz-file')&&selected.dataset.name===name;
 if(!name)throw Error('Choose a saved signal first.');
 if(!current())return;
 if(!await confirmAction(link,{title:'Delete Sub-GHz signal?',message:`Permanently delete ${name} from Highboy?`,accept:'Delete'}))return;
 if(!current())return;
 await deleteSavedSignal(link,{name,path:'/sdcard/subghz/'+name},()=>!current());
 if(!current())return;
 delete selected.dataset.name;selected.textContent='No signal selected';
 for(const id of ['subghz-send','subghz-hold','subghz-delete','subghz-info'])$('#'+id).disabled=true;
 radioResult(`Deleted ${name}`);
}
function bindSubGHzHold(){
 const button=$('#subghz-hold'),epoch=connectionEpoch,origin=page;
 let operation=null;
 const current=()=>link.connected&&connectionEpoch===epoch&&page===origin&&button===$('#subghz-hold')&&heldTX===transmitter;
 const transmitter=new HoldTransmission(async isHeld=>{
  operation=null;if(!current())return;
  const name=$('#subghz-file').dataset.name;
  const payload=encodeSavedSignal({name,path:'/sdcard/subghz/'+name});
  await stopRadio();
  if(!current()||!isHeld())return;
  operation=[9,0x0f];activeRadio=operation;
  await link.command(9,0x11,payload);
  if(current()&&isHeld())radioResult(`Repeating ${name} · release to stop`);
 },async()=>{
  button.classList.remove('transmitting');button.setAttribute('aria-pressed','false');
  if(!current()||!operation||activeRadio!==operation)return;
  await stopRadio();
  if(!current()||activeRadio!==null)return;
  const status=await link.command(9,0x10);
  if(!current()||activeRadio!==null)return;
  if(status.length!==5)throw new Error('Invalid transmitter status.');
  const error=new DataView(status.buffer,status.byteOffset,status.byteLength).getInt32(1,true);
  if(status[0]){activeRadio=[9,0x0f];throw new Error('Transmitter is still stopping. Press Stop transmission again.');}
  if(error)throw new Error(`Transmission failed (0x${(error>>>0).toString(16)}).`);
 });
 heldTX=transmitter;
 const begin=()=>{
  if(!current()||busy||button.disabled||transmitter.pending)return;
  button.classList.add('transmitting');button.setAttribute('aria-pressed','true');
  void run(()=>transmitter.press());
 };
 button.onpointerdown=event=>{if(event.button!==0)return;event.preventDefault();button.setPointerCapture(event.pointerId);begin();};
 button.onpointerup=button.onpointercancel=button.onlostpointercapture=()=>transmitter.release();
 button.onkeydown=event=>{if(![' ','Enter'].includes(event.key))return;event.preventDefault();if(!event.repeat)begin();};
 button.onkeyup=event=>{if([' ','Enter'].includes(event.key)){event.preventDefault();transmitter.release();}};
 button.onblur=()=>transmitter.release();
 button.oncontextmenu=event=>event.preventDefault();
 button.style.touchAction='none';
}
window.addEventListener('blur',()=>heldTX?.release());
document.addEventListener('visibilitychange',()=>{if(document.hidden)heldTX?.release();});

async function commandIr(op,payload){
  isIrCapturing=false;
  const operation=[8,4];activeRadio=operation;
  const response=await link.command(8,op,payload);
  if(activeRadio===operation)activeRadio=null;
  return response;
}
function bindInfrared(){
  const irLink={command:(category,op,payload)=>[1,2,0x22,0x24].includes(op)?commandIr(op,payload):link.command(category,op,payload)};
  let offset=0,history=[];
  const options=(names,start=0)=>names.map((name,index)=>`<option value="${index+start}">${name}</option>`).join('');
  document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Air conditioner','Send the complete appliance state',`<form id="ir-ac-form" class="form"><label>Protocol / brand<select id="ir-ac-brand">${options(acBrands,1)}</select></label><label>Power<select id="ir-ac-power"><option value="1">On</option><option value="0">Off</option></select></label><label>Mode<select id="ir-ac-mode">${options(acModes)}</select></label><label>Temperature (°C)<input id="ir-ac-temperature" type="number" min="16" max="30" step="1" value="25" required></label><label>Fan<select id="ir-ac-fan">${options(acFans)}</select></label><button class="primary" type="submit">Send state</button></form><p class="notice">Protocol support does not cover every model from a brand. GREE Auto requires 25 °C; Dry requires Low fan.</p><p id="ir-ac-status" role="status">No state sent.</p>`));
  const acForm=$('#ir-ac-form'),acEpoch=connectionEpoch;
  const acCurrent=()=>link.connected&&page==='infrared'&&connectionEpoch===acEpoch&&acForm===$('#ir-ac-form');
  acForm.onsubmit=event=>{
    event.preventDefault();void run(async()=>{
      if(!acCurrent())return;
      const status=$('#ir-ac-status');
      try{
        const payload=encodeAcState({brand:Number($('#ir-ac-brand').value),power:$('#ir-ac-power').value==='1',mode:Number($('#ir-ac-mode').value),temperature:Number($('#ir-ac-temperature').value),fan:Number($('#ir-ac-fan').value)});
        status.textContent='Sending appliance state…';await stopRadio();if(!acCurrent())return;
        await commandIr(0x24,payload);if(!acCurrent())return;
        status.textContent='State transmitted. Check the appliance for confirmation.';record('IR air-conditioner state transmitted');
      }catch(error){if(!acCurrent())return;status.textContent=error.message;throw error;}
    });
  };
  document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Universal remote','Try matching codes until your device responds',`<div class="form"><label>Device<select id="ir-universal-device"><option value="tv">TV</option><option value="audio">Sound system</option></select></label><label>Library source<select id="ir-universal-source"><option value="/assets/ir">Built-in</option><option value="/sdcard/ir">microSD</option></select></label><button id="ir-universal-load">Load remote</button></div><p class="notice">One press sends the matching codes in order. Press Stop as soon as your device responds.</p><div id="ir-universal-keys" class="actions"></div><progress id="ir-universal-progress" max="1" value="0"></progress><p id="ir-universal-status" role="status">Choose a device and library.</p><button id="ir-universal-stop" disabled>Stop</button>`));
  const universalControl=$('#ir-universal-stop'),universalEpoch=connectionEpoch;
  const universalCurrent=()=>link.connected&&page==='infrared'&&connectionEpoch===universalEpoch&&universalControl===$('#ir-universal-stop');
  let universalCancelled=false;
  const isUniversalCancelled=()=>universalCancelled||!universalCurrent();
  const cancelUniversal=()=>{universalCancelled=true;};
  $('#ir-universal-stop').onclick=cancelUniversal;
  const universalJob=async (work,stopId='#ir-universal-stop',statusId='#ir-universal-status')=>{
    if(!universalCurrent())return;
    const stopButton=$(stopId),statusNode=$(statusId);
    universalCancelled=false;stopButton.disabled=false;
    const hidden=()=>{if(document.hidden)cancelUniversal();};
    window.addEventListener('blur',cancelUniversal);document.addEventListener('visibilitychange',hidden);link.addEventListener('disconnected',cancelUniversal);
    try{await stopRadio();if(isUniversalCancelled())return;await work();}
    catch(error){if(!universalCurrent())return;statusNode.textContent=error.message;throw error;}
    finally{stopButton.disabled=true;window.removeEventListener('blur',cancelUniversal);document.removeEventListener('visibilitychange',hidden);link.removeEventListener('disconnected',cancelUniversal);}
  };
  document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Burst saved signals','First signal from each .ir file in /sdcard/ir',`<div class="toolbar"><button id="ir-burst-load">Review saved files</button><button id="ir-burst-send" disabled>Start burst</button><button id="ir-burst-stop" disabled>Stop</button></div><div id="ir-burst-files" class="burst-files notice"></div><progress id="ir-burst-progress" max="1" value="0"></progress><p id="ir-burst-status" role="status">Review the files before transmitting. Up to 64 files per burst.</p>`));
  let burstFiles=[];
  $('#ir-burst-stop').onclick=cancelUniversal;
  const burstJob=work=>universalJob(work,'#ir-burst-stop','#ir-burst-status');
  $('#ir-burst-load').onclick=()=>run(()=>burstJob(async()=>{
    burstFiles=[];$('#ir-burst-send').disabled=true;$('#ir-burst-files').replaceChildren();$('#ir-burst-status').textContent='Reading saved files…';
    const result=await loadBurst(link,isUniversalCancelled);
    if(!universalCurrent())return;
    if(result.cancelled){$('#ir-burst-status').textContent='Review cancelled.';return;}
    burstFiles=result.files;
    for(const file of burstFiles){const name=document.createElement('div');name.textContent=file.name;$('#ir-burst-files').append(name);}
    $('#ir-burst-send').disabled=!burstFiles.length;$('#ir-burst-status').textContent=`${burstFiles.length} files ready${result.limited?' · listing limited':''}. Each sends its first signal only.`;
  }));
  $('#ir-burst-send').onclick=()=>run(()=>burstJob(async()=>{
    $('#ir-buttons').replaceChildren();$('#ir-universal-keys').replaceChildren();$('#ir-previous').disabled=true;$('#ir-next').disabled=true;$('#ir-library-name').textContent='Burst selected';
    const bar=$('#ir-burst-progress');bar.value=0;bar.max=burstFiles.length;
    const result=await sendBurst(irLink,burstFiles,{cancelled:isUniversalCancelled,progress:(sent,total,name)=>{if(!universalCurrent())return;bar.value=sent;$('#ir-burst-status').textContent=`${sent}/${total} · ${name}`;}});
    if(!universalCurrent())return;
    $('#ir-burst-status').textContent=`${result.cancelled?'Stopped':'Completed'} · ${result.sent}/${burstFiles.length} signals sent`;
  }));
  $('#ir-universal-load').onclick=()=>run(()=>universalJob(async()=>{
    $('#ir-buttons').replaceChildren();$('#ir-library-name').textContent='Universal remote selected';
    $('#ir-previous').disabled=true;$('#ir-next').disabled=true;$('#ir-universal-keys').replaceChildren();
    $('#ir-universal-status').textContent='Loading matching codes…';
    const groups=await loadUniversal(link,`${$('#ir-universal-source').value}/${$('#ir-universal-device').value}.ir`,isUniversalCancelled);
    if(!universalCurrent())return;
    if(!groups){$('#ir-universal-status').textContent='Loading cancelled.';return;}
    for(const group of groups){
      const button=document.createElement('button');button.textContent=group.name.replaceAll('_',' ');button.title=`${group.indices.length} codes`;
      button.onclick=()=>run(()=>universalJob(async()=>{
        const bar=$('#ir-universal-progress');bar.max=group.indices.length;bar.value=0;
        const result=await sendUniversal(irLink,group.indices,{cancelled:isUniversalCancelled,progress:(sent,total)=>{if(!universalCurrent())return;bar.value=sent;$('#ir-universal-status').textContent=`${group.name} · ${sent}/${total} codes sent`;}});
        if(!universalCurrent())return;
        $('#ir-universal-status').textContent=`${result.cancelled?'Stopped':'Completed'} · ${result.sent}/${group.indices.length} codes sent`;
      }));$('#ir-universal-keys').append(button);
    }
    $('#ir-universal-status').textContent=groups.length?`${groups.length} buttons ready`:'No codes in this library.';
  }));
  document.querySelector('.tool-controls').insertAdjacentHTML('beforeend',panel('Saved signal names','Rename a microSD capture without replacing another file','<button id="ir-rename">Choose signal to rename</button><p id="ir-rename-status" role="status">Single-signal files also update their internal signal name.</p>'));
  $('#ir-rename').onclick=()=>run(async()=>{
    if(!universalCurrent())return;
    const file=await pickFile(link,{title:'Rename saved infrared signal',root:'/sdcard/ir',extensions:['.ir']});if(!file||!universalCurrent())return;
    const name=await requestText(link,{title:'Rename infrared signal',message:'Choose a new name without .ir.',label:'Signal name',value:file.name.replace(/\.ir$/i,''),accept:'Rename'});if(name===null||!universalCurrent())return;
    const payload=encodeIrRename(file.path,name);await stopRadio();if(!universalCurrent())return;
    $('#ir-buttons').replaceChildren();$('#ir-universal-keys').replaceChildren();$('#ir-previous').disabled=true;$('#ir-next').disabled=true;burstFiles=[];$('#ir-burst-send').disabled=true;$('#ir-burst-files').replaceChildren();
    $('#ir-library-name').textContent='Reload library after rename';$('#ir-universal-status').textContent='Reload universal remote';$('#ir-burst-status').textContent='Review saved files again';
    try{await link.command(8,0x25,payload);if(!universalCurrent())return;$('#ir-rename-status').textContent=`Renamed to ${name}.ir`;record('IR signal renamed');}
    catch(error){if(!universalCurrent())return;$('#ir-rename-status').textContent=error.message;throw error;}
  });
  $('#ir-repeat').disabled=!(lastIRFrame||lastIRRaw);$('#ir-save').disabled=!(lastIRFrame||lastIRRaw);
  async function load(){
    if(!universalCurrent())return;
    const data=await link.command(8,0x21,Uint8Array.of(offset&255,offset>>8));
    if(!universalCurrent())return;const {total,rows}=parseIrLibrary(data);
    const buttons=$('#ir-buttons');buttons.replaceChildren();
    for(const signal of rows){const button=document.createElement('button'),name=document.createElement('strong'),meta=document.createElement('small');name.textContent=signal.name;meta.textContent=signal.raw?`RAW · ${signal.frequency/1000} kHz`:signal.protocol;button.append(name,meta);button.title=signal.raw?`${signal.frequency} Hz`:`Address 0x${signal.address.toString(16)} · Command 0x${signal.command.toString(16)}`;button.onclick=()=>run(async()=>{if(!universalCurrent())return;await stopRadio();if(!universalCurrent())return;await commandIr(0x22,Uint8Array.of(signal.index&255,signal.index>>8));if(!universalCurrent())return;record(`IR transmitted: ${signal.name}`);});buttons.append(button);}
    $('#ir-previous').disabled=!history.length;$('#ir-next').disabled=!rows.length||rows[rows.length-1].index+1>=total;
    $('#ir-next').onclick=()=>{if(busy||!universalCurrent())return;history.push(offset);offset=rows[rows.length-1].index+1;void run(load);};
  }
  $('#ir-browse').onclick=()=>run(async()=>{if(!universalCurrent())return;const file=await pickFile(link,{title:'Choose an infrared remote',root:'/sdcard/ir',extensions:['.ir'],sources:[{root:'/sdcard/ir',label:'microSD · saved remotes'},{root:'/assets/ir',label:'Built-in · TV, audio and AC'}]});if(!file||!universalCurrent())return;$('#ir-universal-keys').replaceChildren();$('#ir-universal-status').textContent='Remote library selected.';$('#ir-buttons').replaceChildren();$('#ir-library-name').textContent='Loading '+file.name;await link.command(8,0x20,encode(file.path));if(!universalCurrent())return;offset=0;history=[];await load();if(!universalCurrent())return;$('#ir-library-name').textContent=file.name;});
  $('#ir-previous').onclick=()=>{if(busy||!universalCurrent())return;offset=history.pop()??0;void run(load);};
  $('#ir-repeat').onclick=()=>run(async()=>{if(!universalCurrent()||(!lastIRFrame&&!lastIRRaw))return;const frame=(lastIRRaw||lastIRFrame).slice(),op=lastIRRaw?2:1;await stopRadio();if(!universalCurrent())return;await commandIr(op,frame);if(!universalCurrent())return;radioResult('Captured IR signal transmitted.');});
  $('#ir-save').onclick=()=>{
    if(!universalCurrent()||(!lastIRFrame&&!lastIRRaw))return;
    const raw=!!lastIRRaw,frame=(lastIRRaw||lastIRFrame).slice();
    void run(async()=>{
      if(!universalCurrent())return;
      const name=await requestText(link,{title:'Save infrared capture',message:'Save the selected capture to microSD.',label:'Signal name',accept:'Save'});
      if(!name||!universalCurrent())return;
      if(!/^[A-Za-z0-9_-]{1,31}$/.test(name)){notify('Use 1–31 letters, numbers, underscores or hyphens.',true);return;}
      const status=$('#ir-save-status');
      try{
        const text=raw?serializeIrRawCapture(frame,name):serializeIrCapture(frame,name);
        const path='/sdcard/ir/'+name+'.ir';status.textContent='Checking destination…';
        const stat=await link.command(0,0x41,encode(path));if(!universalCurrent())return;
        if(stat.length!==6)throw new Error('Invalid file status.');
        if(stat[0]){const accepted=await confirmAction(link,{title:'Replace infrared capture?',message:'Replace '+name+'.ir with this capture?',accept:'Replace file'});if(!universalCurrent())return;if(!accepted){status.textContent='Save cancelled; existing file kept.';return;}}
        await uploadFile(link,path,new Blob([text]),(done,total)=>{
          if(universalCurrent())status.textContent=`Saving ${done}/${total} bytes…`;
        },()=>!universalCurrent());
        if(!universalCurrent())return;
        status.textContent=`Saved ${name}.ir`;record('Saved '+name+'.ir');notify('Infrared capture saved.');
      }catch(error){if(!universalCurrent())return;status.textContent='Save failed: '+error.message;throw error;}
    });
  };
}
function renderCaptures(){
  const list=$('#capture-list');if(!list||page!=='subghz')return;list.replaceChildren();
  for(const capture of captures){const button=document.createElement('button');button.className='capture-entry';button.textContent=`${capture.protocol||'RAW'} / ${capture.bits} bits · ${capture.frequency/1000000} MHz`;button.onclick=()=>run(()=>inspectCapture(capture.sequence));list.append(button);}
}
async function inspectCapture(sequence){
  const detail=$('#capture-detail'),epoch=connectionEpoch,ticket={};
  if(!detail||!link.connected||page!=='subghz')return;
  detail.captureRequest=ticket;
  const isCurrent=()=>link.connected&&connectionEpoch===epoch&&page==='subghz'&&detail===$('#capture-detail')&&detail.captureRequest===ticket;
  const request=new Uint8Array(4);new DataView(request.buffer).setUint32(0,sequence,true);
  const text=decode(await link.command(9,0x0b,request));if(!isCurrent())return;
  detail.replaceChildren();const fields=document.createElement('dl');fields.className='details';detail.append(fields);
  const rows=text.split('\n').filter(line=>line.indexOf(':')>0).map(line=>{const split=line.indexOf(':');return [line.slice(0,split),line.slice(split+1).trim()];});
  for(const [name,field] of formatSignalRows(rows)){const row=document.createElement('div'),label=document.createElement('dt'),value=document.createElement('dd');label.textContent=name;value.textContent=field;row.append(label,value);fields.append(row);}
  const saveStatus=document.createElement('p');saveStatus.setAttribute('role','status');detail.append(saveStatus);
  const save=document.createElement('button');save.className='primary';save.textContent='Save to library';detail.append(save);
  save.onclick=()=>{if(!isCurrent())return;void run(async()=>{
    if(!isCurrent())return;
    const name=await requestText(link,{title:'Save Sub-GHz capture',message:'Save this capture to microSD without the .sub extension in its name.',label:'Capture name',accept:'Save'});
    if(!name||!isCurrent())return;
    if(!/^[A-Za-z0-9_-]{1,39}$/.test(name)){notify('Use 1–39 letters, numbers, underscores or hyphens.',true);return;}
    save.disabled=true;saveStatus.textContent='Saving capture…';
    try{if(!isCurrent())return;await link.command(9,0x0c,concat(request,encode(name)));const deadline=Date.now()+15000;
      while(true){if(!isCurrent())return;const status=await link.command(9,0x0d,request);if(!isCurrent())return;if(status.length!==5||status[0]>1)throw new Error('Invalid save status.');if(status[0]){const error=new DataView(status.buffer,status.byteOffset,5).getUint32(1,true);if(error)throw new Error(`Save failed: 0x${error.toString(16)}`);break;}if(Date.now()>deadline)throw new Error('Save is still pending. Check the device before retrying.');await new Promise(resolve=>setTimeout(resolve,300));}
      saveStatus.textContent=`Saved ${name}.sub`;record(`Saved ${name}.sub`);notify('Capture saved to microSD.');
    }catch(error){if(!isCurrent())return;saveStatus.textContent=error.message;throw error;}finally{save.disabled=false;}
  });};
}
const playerSequence=new PlayerSequence();
let playerPaused=false;
let playerLibrary=[];
function renderPlayer(){
 playerSequence.cancel();
 playerLibrary=[];
 $('#content').innerHTML=`<div class="workspace">${panel('Music library','Plays through the Highboy speaker · MP3 and 16-bit PCM WAV','<div class="selected-file"><span id="player-file">No track selected</span><button id="player-browse">Browse music</button><button id="player-library">Music library</button></div><div class="toolbar"><button class="primary" id="player-play" disabled>Play on Highboy</button><button id="player-pause" disabled>Pause</button><button id="player-stop" disabled>Stop</button><button id="player-refresh">Refresh</button><button id="player-volume">Volume</button><button id="player-previous" disabled>Previous track</button><button id="player-next" disabled>Next track</button></div><p id="player-status" role="status">Connect to read playback state</p><progress id="player-progress" max="100" value="0"></progress><label>Seek in WAV<input id="player-seek" type="range" min="0" max="1" value="0" step="1000" disabled></label><p class="hint">WAV supports seeking. MP3 plays sequentially, as on the device. Previous/Next follows the chosen library, or the selected folder when browsing, and wraps at the ends.</p>')}${panel('Playback','The physical screen stays on Companion','<dl class="details"><div><dt>Elapsed</dt><dd id="player-time">0:00</dd></div><div><dt>Duration</dt><dd id="player-duration">—</dd></div><div><dt>Sample rate</dt><dd id="player-rate">—</dd></div></dl>')}${panel('Video library','MP4 · M4V · MOV','<p class="hint">Inspect duration, resolution and metadata. Video playback is unavailable on the device.</p><button id="video-browse">Browse videos</button>')}</div>`;
 for(const [id,direction] of [['player-previous',-1],['player-next',1]])$('#'+id).onclick=()=>runInteractive(async()=>{
  const selected=$('#player-file'),status=$('#player-status'),epoch=connectionEpoch;
  const isCurrent=()=>page==='player'&&link.connected&&epoch===connectionEpoch&&selected===$('#player-file');
  status.textContent='Finding adjacent track…';
  const index=playerLibrary.findIndex(file=>file.path===selected.dataset.path);
  const file=index>=0?playerLibrary[(index+direction+playerLibrary.length)%playerLibrary.length]:await adjacentTrack(link,selected.dataset.path,direction,{isCurrent});
  if(!file||!isCurrent())return;
  status.textContent='Stopping current track…';
  playerSequence.cancel();
  if(await switchTrack(link,file,{isCurrent,isSessionCurrent:()=>epoch===connectionEpoch})&&isCurrent()){playerSequence.arm(file,playerLibrary);selected.textContent=file.name;selected.dataset.path=file.path;await readPlayerStatus(false);}
 });
 $('#player-library').onclick=()=>runInteractive(async()=>{
  const selected=$('#player-file'),epoch=connectionEpoch;const result=await pickMusicLibrary(link);
  if(!result||epoch!==connectionEpoch||page!=='player'||!link.connected||selected!==$('#player-file'))return;
  playerLibrary=result.tracks;selected.textContent=result.file.name;selected.dataset.path=result.file.path;await readPlayerStatus();
 });
 $('#player-volume').onclick=()=>runInteractive(()=>showPlayerVolume(link));
 $('#video-browse').onclick=()=>runInteractive(async()=>{const control=$('#video-browse'),epoch=connectionEpoch;const file=await pickFile(link,{title:'Choose a video',root:'/sdcard',extensions:['.mp4','.m4v','.mov']});if(file&&epoch===connectionEpoch&&page==='player'&&link.connected&&control===$('#video-browse'))await showVideoInfo(link,file);});
 $('#player-browse').onclick=()=>runInteractive(async()=>{
  const selected=$('#player-file'),epoch=connectionEpoch;
  const file=await pickFile(link,{title:'Choose a track',root:'/sdcard',extensions:['.mp3','.wav']});
  if(!file||epoch!==connectionEpoch||page!=='player'||!link.connected||selected!==$('#player-file'))return;
  playerLibrary=[];selected.textContent=file.name;selected.dataset.path=file.path;await readPlayerStatus();
 });
 $('#player-refresh').onclick=()=>runInteractive(readPlayerStatus);
 $('#player-play').onclick=()=>runInteractive(async()=>{const selected=$('#player-file'),epoch=connectionEpoch,file={name:selected.textContent,path:selected.dataset.path};playerSequence.cancel();await link.command(10,0x10,encode(file.path));if(epoch!==connectionEpoch||page!=='player'||!link.connected||selected!==$('#player-file'))return;playerSequence.arm(file,playerLibrary);await readPlayerStatus(false);});
 $('#player-stop').onclick=async()=>{
  playerSequence.cancel();const control=$('#player-stop'),epoch=connectionEpoch;control.disabled=true;
  const current=()=>epoch===connectionEpoch&&page==='player'&&link.connected&&control===$('#player-stop');
  while(busy&&current())await new Promise(resolve=>setTimeout(resolve,50));
  if(current())await run(async()=>{
   try{await link.command(10,0x11);if(current())await readPlayerStatus();}
   catch(error){if(!current())return;if(current()){control.disabled=false;$('#player-status').textContent='Stop not confirmed. Retry Stop or refresh playback state.';}throw error;}
  });
 };
 $('#player-pause').onclick=()=>runInteractive(async()=>{const epoch=connectionEpoch,control=$('#player-pause');await link.command(10,0x12,Uint8Array.of(playerPaused?0:1));if(epoch===connectionEpoch&&page==='player'&&link.connected&&control===$('#player-pause'))await readPlayerStatus();});
 $('#player-seek').onchange=()=>runInteractive(async()=>{const epoch=connectionEpoch,control=$('#player-seek'),payload=new Uint8Array(4);new DataView(payload.buffer).setUint32(0,Number($('#player-seek').value),true);await link.command(10,0x14,payload);if(epoch===connectionEpoch&&page==='player'&&link.connected&&control===$('#player-seek'))await readPlayerStatus();});
 if(link.connected)void run(readPlayerStatus);
}
async function readPlayerStatus(allowAdvance=true){
 const status=$('#player-status'),epoch=connectionEpoch;if(page!=='player'||!status||!link.connected)return;
 const current=()=>page==='player'&&link.connected&&epoch===connectionEpoch&&status===$('#player-status');
 let data;
 try{
  data=await link.command(10,0x13);if(!current())return;
  if(data.length!==18||data[0]>1||data[1]>1)throw new Error('Invalid player status.');
 }catch(error){
  if(!current())return;
  playerSequence.cancel();
  if(current()){
   status.textContent='Playback state unavailable: '+error.message;
   for(const id of ['player-play','player-pause','player-seek','player-previous','player-next'])$('#'+id).disabled=true;
   $('#player-stop').disabled=false;
  }
  throw error;
 }
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),position=data[0]?view.getUint32(2,true):0,duration=data[0]?view.getUint32(6,true):0,rate=data[0]?view.getUint32(10,true):0,error=view.getUint32(14,true);playerPaused=!!data[1];
 const time=ms=>`${Math.floor(ms/60000)}:${String(Math.floor(ms/1000)%60).padStart(2,'0')}`;
 $('#player-time').textContent=time(position);$('#player-duration').textContent=duration?time(duration):'—';$('#player-rate').textContent=rate?`${rate} Hz`:'—';$('#player-progress').value=duration?Math.min(100,100*position/duration):0;
 $('#player-seek').disabled=!data[0]||!duration;$('#player-seek').max=duration||1;if(document.activeElement!==$('#player-seek'))$('#player-seek').value=position;
 $('#player-status').textContent=error?`Playback error 0x${error.toString(16)}`:data[0]?(playerPaused?'Paused':'Playing'):'Stopped';
 for(const id of ['player-previous','player-next'])$('#'+id).disabled=!$('#player-file').dataset.path;
 $('#player-pause').textContent=playerPaused?'Resume':'Pause';$('#player-pause').disabled=!data[0];$('#player-stop').disabled=!data[0];$('#player-play').disabled=!!data[0]||!$('#player-file').dataset.path;
 if(allowAdvance){
  const ended=playerSequence.ended(!!data[0],error);
  if(ended){
   const isCurrent=()=>current()&&playerSequence.current(ended.epoch);
   const index=ended.tracks.findIndex(file=>file.path===ended.file.path);
   const file=index>=0?ended.tracks[(index+1)%ended.tracks.length]:await adjacentTrack(link,ended.file.path,1,{isCurrent});
   if(file&&isCurrent()&&await switchTrack(link,file,{isCurrent,isSessionCurrent:()=>epoch===connectionEpoch})&&isCurrent()){
    playerSequence.arm(file,ended.tracks);playerLibrary=ended.tracks;
    $('#player-file').textContent=file.name;$('#player-file').dataset.path=file.path;
    await readPlayerStatus(false);
   }
  }
 }
}
let diagnosticHistory=new DiagnosticHistory();
function renderDeveloper(){
  diagnosticHistory=new DiagnosticHistory();
  $('#content').innerHTML=`<div class="workspace"><div class="panel-stack">${panel('Diagnostics','P4 memory and bridge health',`<div class="toolbar"><button id="diag-refresh">Refresh</button></div><div id="diag-history" class="memory-history"></div><dl class="details" id="diag-values"><div><dt>Status</dt><dd>Connect to read diagnostics</dd></div></dl><h3>Battery</h3><dl class="details" id="diag-battery"><div><dt>Status</dt><dd>Connect to read battery</dd></div></dl>`)}${panel('Developer tools','The same firmware services, without leaving Companion',`<div class="actions">${action('terminal','terminal','Console')}${action('terminal','scripts','Lua / JavaScript')}${action('update','update','Firmware update')}<button id="pc-monitor">PC Monitor</button></div>`)}</div><div class="panel-stack">${panel('Boot map','Initialization results from this boot','<div class="table-wrap"><table class="data-table"><thead><tr><th scope="col">Subsystem</th><th scope="col">Required</th><th scope="col">Result</th></tr></thead><tbody id="diag-boot"></tbody></table></div>')}${panel('Last reset / crash','Captured at boot; inspecting does not erase the dump','<dl class="details" id="diag-crash"></dl>')}</div></div>`;
  $('#diag-refresh').onclick=()=>run(loadDeveloper);
  $('#pc-monitor').onclick=()=>run(()=>showPcMonitor(link));
  if(link.connected)void run(loadDeveloper);
}
function diagnosticRows(selector,rows){
 const element=$(selector);if(!element)return;element.replaceChildren();
 for(const [label,value] of rows){const row=document.createElement('div'),term=document.createElement('dt'),detail=document.createElement('dd');term.textContent=label;detail.textContent=value;row.append(term,detail);element.append(row);}
}
async function readDiagnostics(){
 const target=$('#diag-values'),epoch=connectionEpoch;
 const current=()=>page==='dev'&&link.connected&&epoch===connectionEpoch&&target&&$('#diag-values')===target;
 if(!current())return;
 try{
 const response=await link.command(0,0x61,Uint8Array.of(2));
 if(!current())return;const data=parseDiagnostics(response);
 diagnosticHistory.add(data);diagnosticHistory.render($('#diag-history'));
 const kib=value=>`${(value/1024).toFixed(1)} KiB`;
 diagnosticRows('#diag-values',[
 ['Uptime',`${Math.floor(data.uptime/3600)}h ${Math.floor(data.uptime/60)%60}m ${data.uptime%60}s`],
 ['Internal free / largest',`${kib(data.internalFree)} / ${kib(data.internalLargest)}`],['Internal minimum',kib(data.internalMinimum)],
 ['PSRAM free / largest',`${kib(data.psramFree)} / ${kib(data.psramLargest)}`],['PSRAM minimum',kib(data.psramMinimum)],['DMA-capable free',kib(data.dmaFree)],
 ['P4 die temperature',data.dieTemperature==null?'Unavailable':`${data.dieTemperature.toFixed(1)} °C`],
 ['C5 bridge',data.c5Alive?'Responding':'Unavailable'],['Required boot stages',data.requiredOk?'Passed':'Failure recorded'],['Boot-loop protection',data.bootLoop?'Active':'Normal'],['Boots / abnormal resets',`${data.boots} / ${data.panics}`],['Consecutive abnormal boots',data.abnormalBoots],
 ]);
 }catch(error){
  if(!current())return;
  diagnosticHistory=new DiagnosticHistory();diagnosticHistory.render($('#diag-history'));
  diagnosticRows('#diag-values',[['Status','Diagnostics unavailable: '+error.message]]);
  throw error;
 }
}
async function loadDeveloper(){
 const target=$('#diag-boot'),epoch=connectionEpoch;
 const current=()=>page==='dev'&&link.connected&&epoch===connectionEpoch&&target&&$('#diag-boot')===target;
 if(!current())return;
 let stages,crash;
 try{
  await readDiagnostics();if(!current())return;
  const bootResponse=await link.command(0,0x62);if(!current())return;stages=parseBootMap(bootResponse);
  const crashResponse=await link.command(0,0x63);if(!current())return;crash=parseLastCrash(crashResponse);
 }catch(error){
  if(!current())return;
  const row=document.createElement('tr'),cell=document.createElement('td');cell.colSpan=3;
  cell.textContent='Boot data unavailable: '+error.message;row.append(cell);target.replaceChildren(row);
  diagnosticRows('#diag-crash',[['Status','Reset data unavailable: '+error.message]]);
  throw error;
 }
 const body=$('#diag-boot');body.replaceChildren();
 for(const stage of stages){const row=document.createElement('tr');for(const value of [stage.name,stage.required?'Yes':'No',stage.error===0?'OK':`0x${(stage.error>>>0).toString(16)}`]){const cell=document.createElement('td');cell.textContent=value;row.append(cell);}body.append(row);}
 const hex=value=>`0x${value.toString(16).padStart(8,'0')}`;
 diagnosticRows('#diag-crash',[['Reason',crash.reason],['Abnormal end',crash.crashed?'Yes':'No'],['Core dump',crash.hasDump?'Available':'None'],['Task',crash.task||'—'],...['pc','mcause','mtval','ra','sp'].map(name=>[name.toUpperCase(),hex(crash[name])])]);
 if(current())await readDeveloperBattery();
}
async function readDeveloperBattery(){
 const target=$('#diag-battery'),epoch=connectionEpoch;
 const current=()=>page==='dev'&&link.connected&&epoch===connectionEpoch&&target&&$('#diag-battery')===target;
 if(!current())return;
 try{
  const response=await link.command(0,0x65);if(!current())return;const data=parseBattery(response);
  diagnosticRows('#diag-battery',[
   ['Status',data.valid?(data.status||'Available'):'Unavailable / stale'],
   ['Level',data.valid&&data.soc!==null?`${data.soc}%${data.estimated?' · voltage estimate':''}`:'Unknown'],
   ['Voltage',data.valid&&data.voltage!==null?`${(data.voltage/1000).toFixed(3)} V`:'Unavailable'],
   ['Current',data.valid&&data.current!==null?`${data.current} mA`:'Unavailable'],
   ['Reading age',data.age===0xffffffff?'Unknown':`${(data.age/1000).toFixed(1)} s`],
  ]);
 }catch(error){if(current())diagnosticRows('#diag-battery',[['Status','Battery reading unavailable: '+error.message]]);}
}
function renderGpio(){
 $('#content').innerHTML=panel('External header','V2.03 pin map and GPIO control','<p>Inspect the 18 header positions, their shared peripherals and supply rails. Reserve the available GPIO to read an input, drive LOW/HIGH or configure 1 kHz PWM.</p><div class="toolbar"><button class="primary" id="gpio-open">Open pin map</button><button id="gpio-spi">SPI workbench</button></div><p class="notice">Shared SPI and I²C pins use their peripheral drivers. Raw GPIO controls cannot take over the display, radios, charger or USB routing.</p>');
 $('#gpio-open').onclick=()=>run(()=>showGpio(link));
 $('#gpio-spi').onclick=()=>run(()=>showHeaderSpi(link));
}
function renderCategory(){
  if(page==='apps'){
    $('#content').innerHTML=panel('Quartermaster','Wardriving and alerts','<p>Record Wi-Fi and Bluetooth observations with GPS, review received-evidence alerts, and save sessions to microSD.</p><button id="quartermaster-open">Open Quartermaster</button>');
    $('#quartermaster-open').onclick=()=>runInteractive(()=>showQuartermaster(link));
    return;
  }
  const descriptions={gpio:'External header and bus tools',apps:'Installed Highboy applications',player:'Media library',dev:'Developer tools'};
  $('#content').innerHTML=panel(navigation.find(([id])=>id===page)[1],descriptions[page],'<p class="notice">This category is being mapped to the native firmware services. Remote controls are not available yet.</p><div class="actions">'+action('folder','folder','Browse files')+action('terminal','terminal','Device terminal')+'</div>');
}
let loraNodeOffset=0,loraNodeHistory=[];
function applySubGHzSettings(config){
 if(page!=='subghz')return;
 $('#subghz-preset').value=config.preset;$('#subghz-hopping').checked=config.frequency===0;
 if(config.frequency){
  const select=$('#subghz-frequency');if(!Array.from(select.options).some(option=>Number(option.value)===config.frequency)){const option=document.createElement('option');option.value=config.frequency;option.textContent=(config.frequency/1e6)+' MHz';select.append(option);}
  select.value=config.frequency;$('#frequency-value').textContent=(config.frequency/1e6)+' MHz';$('#frequency-index').value=Math.max(0,frequencies.indexOf(config.frequency));
 }
 $('#subghz-gate').checked=config.threshold!==-127;if(config.threshold!==-127)$('#subghz-threshold').value=config.threshold;
 for(let index=0;index<5;index++){$('#subghz-field-'+index).textContent=index===2&&!config.fsk?'Not used for OOK':subGHzFieldText(config,index);for(const direction of ['up','down'])$('#subghz-'+direction+'-'+index).disabled=index===2&&!config.fsk;}
 for(const id of ['subghz-read','spectrum-start','subghz-preset','subghz-frequency','frequency-index','subghz-hopping','subghz-reset','subghz-gate'])$('#'+id).disabled=false;
 $('#subghz-threshold').disabled=config.threshold===-127;
 $('#subghz-config-status').textContent=(config.custom?'Custom modem settings':'Preset defaults')+' · Settings apply to the next capture; saved files retain their own radio settings.';
}
async function loadSubGHzSettings(){
 const status=$('#subghz-config-status'),epoch=connectionEpoch;
 const isCurrent=()=>link.connected&&epoch===connectionEpoch&&page==='subghz'&&status?.isConnected&&status===$('#subghz-config-status');
 if(!isCurrent())return;
 status.textContent='Reading current radio settings…';
 try{
  const response=await link.command(9,0x13);if(!isCurrent())return;
  const config=parseSubGHzConfig(response);
  if(isCurrent())applySubGHzSettings(config);
 }catch(error){if(!isCurrent())return;status.textContent=error.message;throw error;}
}
async function saveSubGHzSettings(data){
 const status=$('#subghz-config-status'),epoch=connectionEpoch;
 const isCurrent=()=>link.connected&&epoch===connectionEpoch&&page==='subghz'&&status?.isConnected&&status===$('#subghz-config-status');
 if(!isCurrent())return;
 try{
  const response=await link.command(9,0x14,data);if(!isCurrent())return;
  const config=parseSubGHzConfig(response);
  if(isCurrent())applySubGHzSettings(config);
 }catch(error){
  if(isCurrent()){
   try{await loadSubGHzSettings();}catch{}
   if(isCurrent())status.textContent='Settings not confirmed. Stop capture/analyzer and retry. '+error.message;
  }
  if(isCurrent())throw error;
 }
}
function renderLoRa(){
  $('#content').innerHTML=`<div class="workspace"><div class="panel-stack">${panel('LoRa chat','Choose the same mesh protocol as the other nodes','<div class="form"><label>Protocol<select id="lora-protocol"><option value="2">MeshCore</option><option value="1">Meshtastic</option></select></label><label>MeshCore node name<input id="lora-name" maxlength="23" value="Highboy"></label><div class="toolbar"><button class="primary" id="lora-start">Join mesh</button><button id="lora-stop">Leave mesh</button><button id="lora-announce">Announce node</button></div><p id="lora-status" role="status">Not connected</p><form id="lora-form" class="form"><label>Broadcast message<textarea id="lora-message" maxlength="159" rows="3"></textarea></label><button class="primary">Queue message</button></form></div>')}${panel('MeshCore radio','Saved preferences apply when the next mesh session starts',`<form id="lora-config" class="form"><label>Frequency (MHz)<input id="lora-frequency" type="number" min="150" max="960" step="0.001" required></label><label>Bandwidth<select id="lora-bandwidth">${[7810,10420,15630,20830,31250,41670,62500,125000,250000,500000].map(value=>`<option value="${value}">${value/1000} kHz</option>`).join('')}</select></label><div class="form-grid"><label>Spreading factor<select id="lora-sf">${[5,6,7,8,9,10,11,12].map(value=>`<option>${value}</option>`).join('')}</select></label><label>Coding rate<select id="lora-cr">${[5,6,7,8].map(value=>`<option value="${value}">4/${value}</option>`).join('')}</select></label><label>TX power (dBm)<input id="lora-power" type="number" min="-9" max="22" step="1" required></label></div><button id="lora-save" disabled>Save radio settings</button></form>`)}</div><div class="panel-stack">${panel('Messages','Queue acceptance and transmission are distinct from peer delivery','<pre class="console" id="radio-output"></pre>')}${panel('Nearby nodes & contacts','Signal readings are shown only when observed over RF','<div class="toolbar"><button id="lora-nodes-refresh">Refresh nodes</button><button id="lora-nodes-prev" disabled>← Previous</button><button id="lora-nodes-next" disabled>Next →</button></div><div id="lora-nodes" class="capture-list"></div>')}</div></div>`;
  const alertsPanel=document.createElement('div');
  alertsPanel.innerHTML=panel('Message alerts','Shared by Meshtastic and MeshCore. On-device banners wait until the screen is available.', '<button data-alerts-read>Read preference</button><label><input type="checkbox" data-alerts-toggle disabled> Notify incoming mesh messages</label><p data-alerts-status role="status">Read the saved preference before editing.</p>');
  $('#content .workspace>div').append(alertsPanel);loraAlertsEditor=bindLoRaAlerts(link,alertsPanel,run);
  const labPanel=document.createElement('div');
  labPanel.innerHTML=panel('Radio Lab','Receive-only diagnostics, RSSI history and packet counters','<button id="lora-lab-open">Open Radio Lab</button>');
  $('#content .workspace>div').append(labPanel);
  $('#lora-lab-open').onclick=()=>run(()=>showLoRaLab(link));
  const telemetryPanel=document.createElement('div');
  telemetryPanel.innerHTML=panel('Radio telemetry','SX1262 measurements for the active Companion mesh session. Counters are native 16-bit values and may wrap.', '<button id="lora-telemetry-refresh">Read radio</button><dl id="lora-telemetry" class="info-grid"></dl><p id="lora-telemetry-status" role="status">Join a mesh, then read radio measurements.</p>');
  $('#content .workspace>div').append(telemetryPanel);
  $('#lora-telemetry-refresh').onclick=()=>run(async()=>{
   const button=$('#lora-telemetry-refresh'),message=$('#lora-telemetry-status'),list=$('#lora-telemetry'),epoch=connectionEpoch;
   const current=()=>link.connected&&epoch===connectionEpoch&&page==='lora'&&message.isConnected&&message===$('#lora-telemetry-status');
   if(!current())return;button.disabled=true;list.replaceChildren();message.textContent='Reading radio measurements…';
   try{
    const response=await link.command(14,0x18);if(!current())return;const sample=parseLoRaTelemetry(response);
    message.textContent=sample.running?'Snapshot · Refresh to measure again.':'No active Companion mesh session.';
    for(const [name,value] of [['RSSI',sample.rssi===null?'Unavailable':sample.rssi+' dBm'],['Received packets',sample.received??'Unavailable'],['CRC errors',sample.crcErrors??'Unavailable'],['Header errors',sample.headerErrors??'Unavailable']]){
     const term=document.createElement('dt'),detail=document.createElement('dd');term.textContent=name;detail.textContent=String(value);list.append(term,detail);
    }
   }catch(error){if(!current())return;message.textContent=error.message;throw error;}finally{if(current())button.disabled=false;}
  });
  const positionPanel=document.createElement('div');
  positionPanel.innerHTML=panel('Meshtastic position','Fixed coordinates shared with the mesh. Broadcasting follows the selected device role.', '<button id="mt-position-read">Read saved position</button><form id="mt-position-form" class="form"><label><input id="mt-position-enabled" type="checkbox" disabled> Share fixed position</label><div class="form-grid"><label>Latitude<input id="mt-position-lat" type="number" min="-90" max="90" step="0.0000001" required disabled></label><label>Longitude<input id="mt-position-lon" type="number" min="-180" max="180" step="0.0000001" required disabled></label><label>Altitude (m)<input id="mt-position-alt" type="number" step="1" required disabled></label></div><button id="mt-position-save" disabled>Save position</button></form><p id="mt-position-status" role="status">Join Meshtastic, then read the saved position.</p>');
  $('#content .workspace>div').append(positionPanel);
  loraPositionEditor=bindLoRaPosition(link,positionPanel,run);
  const mcPositionPanel=document.createElement('div');
  mcPositionPanel.innerHTML=panel('MeshCore position','Coordinates included in node advertisements. MeshCore uses six decimal places and does not share altitude.', '<button id="mc-position-read">Read saved position</button><form id="mc-position-form" class="form"><label><input id="mc-position-enabled" type="checkbox" disabled> Share coordinates</label><div class="form-grid"><label>Latitude<input id="mc-position-lat" type="number" min="-90" max="90" step="0.000001" required disabled></label><label>Longitude<input id="mc-position-lon" type="number" min="-180" max="180" step="0.000001" required disabled></label></div><input id="mc-position-alt" type="hidden" value="0"><button id="mc-position-save" disabled>Save position</button></form><p id="mc-position-status" role="status">Join MeshCore, then read the saved position.</p>');
  $('#content .workspace>div').append(mcPositionPanel);
  meshcorePositionEditor=bindLoRaPosition(link,mcPositionPanel,run,{meshcore:true});
  const mtPanel=document.createElement('div');
  mtPanel.innerHTML=panel('Meshtastic radio','Join Meshtastic to read preferences. Region/preset apply on rejoin; role changes live with its default rebroadcast policy.',`<div class="toolbar"><button id="mt-reload">Read preferences</button></div><div class="form-grid">${['Region','Modem preset','Device role'].map((name,kind)=>`<form id="mt-form-${kind}" class="form"><label>${name}<select id="mt-choice-${kind}" disabled></select></label><button id="mt-save-${kind}" disabled>Save ${name.toLowerCase()}</button></form>`).join('')}</div><p id="mt-status" role="status">Not loaded</p>`);
  $('#content .workspace>div').append(mtPanel);
  const channelPanel=document.createElement('div');
  channelPanel.innerHTML=panel('Meshtastic channels','Rename keeps the active key and role. An unused slot gets a new random key and becomes secondary.',`<div class="toolbar"><button id="mt-channels-reload">Read channels</button></div><p id="mt-channels-status" role="status">Join Meshtastic to manage channels.</p><div id="mt-channels" class="capture-list"></div>`);
  $('#content .workspace>div').append(channelPanel);
  $('#mt-channels-reload').onclick=()=>run(loadMeshtasticChannels);
  const mcChannelPanel=document.createElement('div');
  mcChannelPanel.innerHTML=panel('MeshCore channels','Rename keeps the active key. Creating an unused slot generates a new random key.',`<div class="toolbar"><button id="mc-channels-reload">Read channels</button></div><p id="mc-channels-status" role="status">Join MeshCore to manage channels.</p><div id="mc-channels" class="capture-list"></div>`);
  $('#content .workspace>div').append(mcChannelPanel);
  $('#mc-channels-reload').onclick=()=>run(()=>loadMeshtasticChannels('mc'));

  $('#mt-reload').onclick=()=>run(loadMeshtasticOptions);
  for(const kind of [0,1,2])$('#mt-form-'+kind).onsubmit=event=>{event.preventDefault();void run(async()=>{
    const select=$('#mt-choice-'+kind),value=Number(select.value);
    if(select.disabled||!Number.isInteger(value)||value<0||value>255)throw new Error('Read Meshtastic preferences first.');
    const status=$('#mt-status');status.textContent='Saving preference…';
    try{await link.command(13,0x23,Uint8Array.of(kind,value));await loadMeshtasticOptions();if(status.isConnected)status.textContent=kind===2?'Role and default rebroadcast policy saved.':'Saved. Leave and rejoin Meshtastic to apply.';}
    catch(error){if(status.isConnected)status.textContent=kind===2?'Role/policy may be partially saved. Read preferences and retry. '+error.message:error.message;throw error;}
  });};
  $('#radio-output').textContent=radioEvents.join('\n\n');
  $('#lora-protocol').onchange=()=>{$('#lora-name').disabled=$('#lora-protocol').value==='1';};
  $('#lora-start').onclick=()=>run(async()=>{await stopRadio();const name=encode($('#lora-name').value);if(name.length>23)throw new Error('Node name exceeds 23 UTF-8 bytes.');const data=new Uint8Array(1+name.length);data[0]=Number($('#lora-protocol').value);data.set(name,1);await link.command(14,0x13,data);activeRadio=[14,0x11];radioResult('Joined mesh.');await readLoRaStatus();await loadLoRaNodes();});
  $('#lora-stop').onclick=()=>run(async()=>{await stopRadio();await readLoRaStatus();});
  $('#lora-announce').onclick=()=>run(()=>link.command(14,0x17),'Node announcement queued');
  $('#lora-form').onsubmit=event=>{event.preventDefault();void run(async()=>{const text=$('#lora-message').value;if(!encode(text).length||encode(text).length>159)throw new Error('Use 1–159 UTF-8 bytes.');await link.command(14,0x12,encode(text));radioResult('Queued: '+text);$('#lora-message').value='';await readLoRaStatus();});};
  $('#lora-config').onsubmit=event=>{event.preventDefault();void run(async()=>{const data=encodeMeshConfig({frequency:Math.round(Number($('#lora-frequency').value)*1e6),bandwidth:Number($('#lora-bandwidth').value),sf:Number($('#lora-sf').value),cr:Number($('#lora-cr').value),power:Number($('#lora-power').value)});await link.command(13,0x21,data);await loadMeshConfig();},'Radio settings saved for the next mesh session');};
  $('#lora-nodes-refresh').onclick=()=>run(async()=>{loraNodeOffset=0;loraNodeHistory=[];await loadLoRaNodes();});
  $('#lora-nodes-prev').onclick=()=>run(async()=>{loraNodeOffset=loraNodeHistory.pop()??0;await loadLoRaNodes();});
  if(link.connected)void run(async()=>{await loadMeshConfig();await readLoRaStatus();});
}
async function loadMeshtasticOptions(){
 const status=$('#mt-status'),epoch=connectionEpoch;
 const current=()=>page==='lora'&&link.connected&&epoch===connectionEpoch&&status?.isConnected&&status===$('#mt-status');
 if(!current())return;
 status.textContent='Reading saved preferences…';
 for(const kind of [0,1,2]){$('#mt-choice-'+kind).disabled=true;$('#mt-save-'+kind).disabled=true;}
 try{
  const catalogs=[];for(const kind of [0,1,2]){const data=await link.command(13,0x22,Uint8Array.of(kind));if(!current())return;catalogs.push(parseMeshtasticOptions(data,kind));}
  catalogs.forEach((catalog,kind)=>{const select=$('#mt-choice-'+kind);select.replaceChildren();for(const item of catalog.options){const option=document.createElement('option');option.value=item.id;option.textContent=item.name;select.append(option);}select.value=catalog.selected;select.disabled=false;$('#mt-save-'+kind).disabled=false;});
  status.textContent='Saved preferences loaded. Region/preset apply on rejoin; role applies live.';
 }catch(error){if(current())status.textContent='Join Meshtastic, then read preferences. '+error.message;throw error;}
}
async function loadMeshtasticChannels(protocol='mt'){
 const isMeshCore=protocol==='mc',prefix=isMeshCore?'mc':'mt',readOp=isMeshCore?0x26:0x24,writeOp=isMeshCore?0x27:0x25;
 const list=$('#'+prefix+'-channels'),status=$('#'+prefix+'-channels-status');if(!list||!status)return;
 const epoch=connectionEpoch;
 const current=()=>page==='lora'&&link.connected&&epoch===connectionEpoch&&list.isConnected&&list===$('#'+prefix+'-channels')&&status===$('#'+prefix+'-channels-status');
 if(!current())return;
 list.replaceChildren();status.textContent='Reading channel slots…';
 try{
  const channels=[];for(let index=0;index<8;index++){const data=await link.command(13,readOp,Uint8Array.of(index));if(!current())return;channels.push(parseMeshtasticChannel(data,index));}
  for(const channel of channels){
   const row=document.createElement('div'),name=document.createElement('strong'),detail=document.createElement('small'),rename=document.createElement('button'),disable=document.createElement('button');
   row.className='node-entry node-controls';name.textContent=`${channel.index+1}. ${channel.name||'Unused slot'}`;
   detail.textContent=isMeshCore?`${channel.used?'Enabled':'Disabled'} · hash 0x${channel.hash.toString(16).padStart(2,'0')}`:`${channel.used?channel.role:'Disabled'} · ID ${channel.id} · hash 0x${channel.hash.toString(16).padStart(2,'0')}`;
   rename.textContent=channel.used?'Rename':'Create';disable.textContent='Disable';disable.disabled=!channel.used;
   const save=async value=>{if(!current())return;status.textContent='Saving channel…';try{await link.command(13,writeOp,encodeMeshtasticChannel(channel.index,value));if(current()){await loadMeshtasticChannels(protocol);if(current())status.textContent='Channel saved.';}}catch(error){if(current())status.textContent=error.message;throw error;}};
   const choiceCurrent=()=>current()&&Array.from(list.children).includes(row);
   rename.onclick=()=>run(async()=>{if(!choiceCurrent())return;const value=await requestText(link,{title:channel.used?'Rename channel':'Create channel',message:'Channel names support up to 31 UTF-8 bytes.',label:'Channel name',value:channel.name,accept:channel.used?'Rename':'Create'});if(value!==null&&choiceCurrent())await save(value);});
   disable.onclick=()=>run(async()=>{if(!choiceCurrent())return;const accepted=await confirmAction(link,{title:'Disable channel?',message:`Disable channel ${channel.index+1} (${channel.name||'unnamed'})?`,accept:'Disable'});if(accepted&&choiceCurrent())await save(null);});
   row.append(name,detail,rename,disable);list.append(row);
  }
  status.textContent='Channel keys stay on Highboy. Newly created channels need matching keys on peers.';
 }catch(error){if(current())status.textContent='Could not read channels. '+error.message;throw error;}
}
async function loadMeshConfig(){
 const field=$('#lora-frequency'),epoch=connectionEpoch;
 const current=()=>page==='lora'&&link.connected&&epoch===connectionEpoch&&field&&field===$('#lora-frequency');
 if(!current())return;
 const data=await link.command(13,0x20);if(!current())return;
 const config=parseMeshConfig(data);
 $('#lora-frequency').value=config.frequency/1e6;$('#lora-bandwidth').value=config.bandwidth;$('#lora-sf').value=config.sf;$('#lora-cr').value=config.cr;$('#lora-power').value=config.power;$('#lora-save').disabled=false;
}
async function readLoRaStatus(){
 const panel=$('#lora-status'),epoch=connectionEpoch;
 const current=()=>page==='lora'&&link.connected&&epoch===connectionEpoch&&panel&&panel===$('#lora-status');
 if(!current())return;
 const data=await link.command(14,0x15);if(!current())return;
 const status=parseLoRaStatus(data);
 $('#lora-status').textContent=`${status.protocol} · ${status.queued} queued · ${status.completed} submitted to radio${status.processing?' · transmitting':''}${status.error?' · Last error 0x'+status.error.toString(16):''}`;
 $('#lora-start').disabled=status.owned;$('#lora-stop').disabled=!status.owned;$('#lora-announce').disabled=!status.running;
 const canConfigure=status.owned&&status.running&&status.protocol==='Meshtastic';
 loraPositionEditor?.setActive(canConfigure);
 $('#mt-reload').disabled=!canConfigure;
 $('#mt-channels-reload').disabled=!canConfigure;
 const canConfigureMeshCore=status.owned&&status.running&&status.protocol==='MeshCore';
 meshcorePositionEditor?.setActive(canConfigureMeshCore);
 $('#mc-channels-reload').disabled=!canConfigureMeshCore;
 if(!canConfigureMeshCore)$('#mc-channels').replaceChildren();
 if(!canConfigure)$('#mt-channels').replaceChildren();
 if(!canConfigure){
  for(const kind of [0,1,2]){$('#mt-choice-'+kind).disabled=true;$('#mt-save-'+kind).disabled=true;}
  $('#mt-status').textContent='Join Meshtastic to read its saved preferences.';
 }
}
async function loadLoRaNodes(){
 const list=$('#lora-nodes'),epoch=connectionEpoch,offset=loraNodeOffset;
 const current=()=>page==='lora'&&link.connected&&epoch===connectionEpoch&&list&&list===$('#lora-nodes')&&offset===loraNodeOffset;
 if(!current())return;
 const data=await link.command(14,0x14,Uint8Array.of(offset&255,offset>>8));if(!current())return;
 const {total,nodes}=parseLoRaNodes(data);list.replaceChildren();
 if(!nodes.length){const empty=document.createElement('p');empty.className='notice';empty.textContent='No nodes on this page. Announce your node and wait for nearby radios.';list.append(empty);}
 for(const node of nodes){const row=document.createElement('div'),name=document.createElement('strong'),detail=document.createElement('small'),button=document.createElement('button');row.className='node-entry node-controls';name.textContent=node.name||hex(node.identity);detail.textContent=node.hasRF?`${node.rssi} dBm · SNR ${node.snr} dB · ${node.hasSeen?node.age+'s ago':'age unknown'}`:'Saved contact · no local RF observation';button.textContent='Direct message';button.onclick=()=>run(async()=>{if(!current())return;const queued=await showLoRaMessage(link,node);if(queued&&current()){radioResult('Message queued to '+(node.name||hex(node.identity)));if(page==='lora'&&link.connected)await readLoRaStatus();}});row.append(name,detail,button);if(node.identity.length===4){const trace=document.createElement('button');trace.textContent='Trace route';trace.onclick=()=>run(()=>current()?showTraceroute(link,node):undefined);row.append(trace);}list.append(row);}
 $('#lora-nodes-prev').disabled=!loraNodeHistory.length;$('#lora-nodes-next').disabled=!nodes.length||nodes[nodes.length-1].index+1>=total;
 $('#lora-nodes-next').onclick=()=>run(async()=>{if(!current())return;loraNodeHistory.push(offset);loraNodeOffset=nodes[nodes.length-1].index+1;await loadLoRaNodes();});
}
let scriptGeneration=0,scriptStatusSequence=0;
function renderScripts(){
  $('#content').innerHTML=`<div class="workspace">${panel('Lua & JavaScript','Run scripts from /sdcard/scripts using the native interpreter','<div class="form"><div class="selected-file"><span id="lua-file">No script selected</span><button id="lua-pick">Browse scripts</button></div><p id="lua-file-meta" class="muted">Choose a script to inspect its contents before running.</p><div class="toolbar"><button id="lua-review" disabled>Review script</button><button class="primary" id="lua-run" disabled>Run script</button><button id="lua-stop" disabled>Stop</button><button id="lua-refresh">Refresh</button></div><p id="lua-status" role="status">Connect to read interpreter state</p><details id="lua-diagnostic" hidden><summary>Interpreter details</summary><pre id="lua-error"></pre></details><div id="lua-consent" hidden><p id="lua-caps"></p><div class="toolbar"><button id="lua-deny">Deny</button><button id="lua-allow">Allow this run</button></div></div></div>')}${panel('Output','Live interpreter output · bounded to the latest 2,800 bytes','<pre class="console" id="lua-output"></pre>')}</div>`;
  $('#lua-pick').onclick=()=>runInteractive(async()=>{
    const selected=$('#lua-file'),epoch=connectionEpoch;
    const file=await pickFile(link,{title:'Choose Lua / JavaScript',root:'/sdcard/scripts',extensions:['.js','.lua']});
    if(!file||epoch!==connectionEpoch||page!=='scripts'||!link.connected||selected!==$('#lua-file'))return;
    const name=validateScriptFile(file);
    if(!Number.isInteger(file.size)||file.size<0)throw new Error('Invalid script file size.');
    selected.textContent=name;selected.dataset.name=name;
    $('#lua-file-meta').textContent=`${name.endsWith('.lua')?'Lua':'JavaScript'} · ${file.size} bytes · microSD`;
    const review=$('#lua-review');review.disabled=false;
    review.onclick=()=>runInteractive(async()=>{
      if(epoch!==connectionEpoch||page!=='scripts'||!link.connected||selected!==$('#lua-file')||review!==$('#lua-review')||review.disabled)return;
      await previewTextFile(link,file);
    });
    await readLuaStatus();
  });
  $('#lua-run').onclick=()=>runInteractive(async()=>{
    const statusNode=$('#lua-status'),name=$('#lua-file').dataset.name;
    if(!name||page!=='scripts'||!link.connected||$('#lua-run').disabled)return;
    const epoch=connectionEpoch;
    const current=()=>page==='scripts'&&link.connected&&epoch===connectionEpoch&&statusNode===$('#lua-status');
    $('#lua-run').disabled=true;$('#lua-stop').disabled=true;
    statusNode.textContent='Starting script…';statusNode.classList.remove('error');
    try{await link.command(0,0x5d,encode(name));if(current())await readLuaStatus();}
    catch(error){if(!current())return;if(current()){statusNode.textContent='Start or status not confirmed. Refresh to check the interpreter, or Stop before retrying.';statusNode.classList.add('error');$('#lua-run').disabled=true;$('#lua-stop').disabled=false;}throw error;}
  });
  $('#lua-stop').onclick=()=>runInteractive(async()=>{
    const node=$('#lua-status'),epoch=connectionEpoch;
    const current=()=>page==='scripts'&&link.connected&&epoch===connectionEpoch&&node===$('#lua-status');
    if(!current())return;node.textContent='Stopping script…';
    try{await link.command(0,0x5f);if(current())await readLuaStatus();}
    catch(error){if(!current())return;node.textContent='Stop not confirmed. Retry Stop or refresh interpreter state.';node.classList.add('error');throw error;}
  });
  $('#lua-refresh').onclick=()=>runInteractive(readLuaStatus);
  const consent=allow=>runInteractive(async()=>{
    const node=$('#lua-status'),epoch=connectionEpoch;
    const current=()=>page==='scripts'&&link.connected&&epoch===connectionEpoch&&node===$('#lua-status');
    if(!current()||$('#lua-consent').hidden||$('#'+(allow?'lua-allow':'lua-deny')).disabled)return;
    const data=new Uint8Array(5);new DataView(data.buffer).setUint32(0,scriptGeneration,true);data[4]=allow?1:0;
    $('#lua-allow').disabled=true;$('#lua-deny').disabled=true;node.textContent='Submitting permission decision…';
    try{await link.command(0,0x60,data);if(current())await readLuaStatus();}
    catch(error){if(!current())return;node.textContent='Permission decision not confirmed. Refresh interpreter state before retrying.';node.classList.add('error');throw error;}
  });
  $('#lua-allow').onclick=()=>consent(true);$('#lua-deny').onclick=()=>consent(false);
  if(link.connected)void run(readLuaStatus);
}
async function readLuaStatus(background=false){
  const statusNode=$('#lua-status');
  if(page!=='scripts'||!statusNode||!link.connected)return;
  const epoch=connectionEpoch,sequence=++scriptStatusSequence;
  const current=()=>page==='scripts'&&link.connected&&epoch===connectionEpoch&&sequence===scriptStatusSequence&&statusNode===$('#lua-status');
  if(!background){
    if($('#lua-diagnostic'))$('#lua-diagnostic').hidden=true;
    $('#lua-consent').hidden=true;
    for(const id of ['lua-run','lua-stop','lua-allow','lua-deny'])$('#'+id).disabled=true;
    statusNode.textContent='Checking interpreter state…';statusNode.classList.remove('error');
  }
  try{
    const data=await link.command(0,0x5e);
    if(!current())return;
    const info=parseScriptStatus(data);
    scriptGeneration=info.generation;statusNode.classList.remove('error');
    statusNode.textContent=(info.name?info.name+' · ':'')+info.status;
    const diagnostic=$('#lua-diagnostic');
    if(diagnostic){diagnostic.hidden=info.status!=='Stopped'||!info.detail;$('#lua-error').textContent=info.detail||'';}
    $('#lua-output').textContent=info.output;
    $('#lua-consent').hidden=!info.consent;
    $('#lua-caps').textContent='Requested permissions: '+scriptPermissions(info.caps).join('; ')+'.';
    $('#lua-allow').disabled=!info.consent;$('#lua-deny').disabled=!info.consent;
    $('#lua-run').disabled=info.running||!$('#lua-file').dataset.name;$('#lua-stop').disabled=!info.running;
  }catch(error){
    if(!current())return;
    $('#lua-consent').hidden=true;
    for(const id of ['lua-run','lua-allow','lua-deny'])$('#'+id).disabled=true;
    statusNode.textContent='Interpreter state unavailable: '+error.message+'. Stop is available to cancel a possible active script.';
    statusNode.classList.add('error');$('#lua-stop').disabled=false;
    throw error;
  }
}

link.addEventListener('disconnected',()=>{
 if(page!=='scripts')return;
 $('#lua-status').textContent='Connection lost. Reconnect to confirm interpreter state.';
 if($('#lua-diagnostic'))$('#lua-diagnostic').hidden=true;
 $('#lua-consent').hidden=true;
 for(const id of ['lua-run','lua-stop','lua-allow','lua-deny','lua-review'])$('#'+id).disabled=true;
});

function hex(bytes){return '0x'+Array.from(bytes,byte=>byte.toString(16).padStart(2,'0')).join('').toUpperCase();}
link.addEventListener('stream',event=>{
  const {category,op,payload:data}=event.detail;
  if(category===14&&op===0x60&&data.length>=9&&9+data[8]<=data.length){radioResult(decode(data.slice(9,9+data[8]))+': '+decode(data.slice(9+data[8])));}
  else if(category===spectrumCommands.category&&op===spectrumCommands.line&&page==='subghz'&&spectrumView&&activeRadio?.[1]===spectrumCommands.stop){try{spectrumView.accept(data);}catch(error){notify(error.message,true);}}
  else if(category===9&&op===2){
    if(data.length<20||data.length!==20+data[19])return;
    const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
    captures.unshift({sequence:view.getUint32(0,true),frequency:view.getUint32(5,true),bits:data[9],protocol:decode(data.slice(20))});captures.splice(32);renderCaptures();
    const summary=`${decode(data.slice(20))||'RAW'} / ${data[9]} bits · ${(view.getUint32(5,true)/1000000).toFixed(3)} MHz`;
    const detail=data[4]===2?'Format only (RX)':`Key 0x${view.getUint32(15,true).toString(16).toUpperCase()} · Serial 0x${view.getUint32(11,true).toString(16).toUpperCase()} · Button ${data[10]}`;
    radioResult(summary+"\n"+detail);
  }else if(category===8&&op===8&&page==='infrared'&&isIrCapturing&&activeRadio?.[0]===8){
    try{const raw=parseIrRaw(data);lastIRRaw=data.slice();lastIRFrame=null;if($('#ir-repeat')){$('#ir-repeat').disabled=false;$('#ir-save').disabled=false;}renderTag($('#capture-detail'),[['Format','RAW'],['Pulses',String(raw.pulses.length)],['Duration',`${(raw.duration/1000).toFixed(1)} ms`],['Assumed carrier',`${raw.frequency/1000} kHz`]]);radioResult(`IR RAW · ${raw.pulses.length} pulses · ${(raw.duration/1000).toFixed(1)} ms · assumed ${raw.frequency/1000} kHz`);}catch(error){radioResult(error.message);}
  }else if(category===8&&op===5&&page==='infrared'&&isIrCapturing&&activeRadio?.[0]===8){
    try{const capture=parseIrCapture(data);lastIRRaw=null;lastIRFrame=data.slice();$('#ir-repeat').disabled=false;$('#ir-save').disabled=false;renderTag($('#capture-detail'),capture.rows);radioResult(`${capture.protocol} signal received.`);}catch(error){radioResult(error.message);}
  }
});
link.addEventListener('disconnected',()=>{isIrCapturing=false;heldTX?.release();activeRadio=null;});

const screenFrames=new ScreenFrames();let screenRunning=false,screenGeneration=0;
function renderScreen(){
  $('#content').innerHTML=panel('Live display','Read-only view · use physical BACK on Highboy to end Companion',`<div class="toolbar"><button class="primary" id="screen-start">Start live view</button><button id="screen-stop" disabled>Stop</button><span id="screen-state">Not streaming</span></div><div class="screen-preview"><canvas id="device-screen" width="240" height="320" aria-label="Highboy display"></canvas></div>`);
  $('#screen-start').disabled=!link.connected;
  $('#screen-start').onclick=()=>run(async()=>{
    if(!link.connected||screenRunning)return;
    const target=$('#screen-state'),generation=screenGeneration;
    const current=()=>link.connected&&generation===screenGeneration&&$('#screen-state')===target;
    screenFrames.reset();screenRunning=true;$('#screen-start').disabled=true;$('#screen-stop').disabled=false;
    target.textContent='Starting live view…';
    try{await link.command(7,1);if(current())target.textContent='Waiting for first frame…';}
    catch(error){if(!current())return;target.textContent='Start not confirmed. Stop to release the stream, then retry.';throw error;}
  });
  $('#screen-stop').onclick=()=>run(stopScreen);
}
async function stopScreen(){
  const target=$('#screen-state'),generation=screenGeneration;
  const current=()=>link.connected&&generation===screenGeneration;
  if(!current())return;
  if(target)target.textContent='Stopping live view…';
  try{await link.command(7,2);}catch(error){
    if(!current())return;
    if(target&&$('#screen-state')===target)target.textContent='Stop not confirmed. Retry Stop to release the stream. '+error.message;
    throw error;
  }
  if(!current())return;
  screenRunning=false;screenFrames.reset();
  if(target&&$('#screen-state')===target){$('#screen-start').disabled=!link.connected;$('#screen-stop').disabled=true;target.textContent='Stopped';}
}
link.addEventListener('stream',event=>{
  const frame=event.detail;if(frame.category!==7||frame.op!==4||page!=='screen'||!screenRunning||!link.connected)return;
  try{const image=screenFrames.accept(frame.payload);if(!image)return;
    const canvas=$('#device-screen');canvas.width=image.width;canvas.height=image.height;
    canvas.getContext('2d').putImageData(new ImageData(image.pixels,image.width,image.height),0,0);
    $('#screen-state').textContent=`${image.width} × ${image.height} · Live`;
  }catch(error){screenFrames.reset();$('#screen-state').textContent=error.message;}
});
link.addEventListener('disconnected',()=>{screenGeneration++;screenRunning=false;screenFrames.reset();if(page==='screen'&&$('#screen-state')){$('#screen-start').disabled=true;$('#screen-stop').disabled=true;$('#screen-state').textContent='Disconnected. Live view stopped.';}});

let survey=null,surveyTimer=null;
function disposeSurvey(){
  clearTimeout(surveyTimer);surveyTimer=null;
  if(survey)survey.dispose();survey=null;
}
function renderRadioScan(){
  disposeSurvey();const wifi=page==='wifi';
  $('#content').innerHTML=`${wifi?panel('Network connection','Station uplink and the Highboy hotspot','<div class="toolbar"><button id="wifi-identity">Refresh connection</button><button id="wifi-hotspot-settings">Hotspot preferences</button><button id="wifi-region">Wi-Fi region</button><button id="wifi-ethernet">Share USB Ethernet</button><button id="wifi-saved">Saved networks</button><button id="wifi-disconnect">Disconnect uplink</button></div><div class="form-grid"><dl class="details" id="wifi-station"></dl><dl class="details" id="wifi-hotspot"></dl></div><p class="notice">The hotspot stays on while WebUI is open. Hotspot preference changes are saved for the next restart.</p>')+`<div class="grid">${panel('Scan / recon','Discover services on your connected network','<p class="muted">Choose a host, subnet or address range. Review open ports and service banners, or revisit a saved scan.</p><div class="toolbar"><button id="wifi-port-scanner">Port scanner</button><button id="wifi-port-archives">Saved scans</button></div>')}${panel('Packet capture','Listen on the current Highboy AP channel','<p class="muted">Inspect live traffic or record RAW, beacon, probe, EAPOL and PMKID frames to microSD. The AP channel is preserved to keep this connection available.</p><div class="toolbar"><button id="wifi-monitor">Packet monitor</button><button id="wifi-sd-capture">Capture to microSD</button></div>')}</div>`:''}${panel(wifi?'Wi-Fi survey':'Bluetooth discovery',wifi?'Continuous nearby network survey · inspect any result as it arrives':'Nearby BLE advertisements · address, signal and advertised services',`<div class="toolbar"><button class="primary" id="radio-scan">${wifi?'Start survey':'Scan Bluetooth'}</button><button id="radio-scan-stop" disabled>Stop after this pass</button><span id="scan-status" role="status">Ready</span></div><div id="radio-results" class="empty">${wifi?'Connect to begin the survey.':'Start a scan to discover nearby devices.'}</div>`)}`;
  if(!wifi){
    const controls=document.createElement('div');
    controls.innerHTML=panel('Bluetooth radio','Live state from the C5 · independent of the Wi-Fi WebUI connection','<dl class="details" id="bluetooth-identity"></dl><div class="toolbar"><button id="bluetooth-refresh">Refresh state</button><button id="bluetooth-start">Enable Bluetooth</button><button id="bluetooth-stop">Disable Bluetooth</button></div><div class="toolbar"><button id="bluetooth-advertise">Start advertising</button><button id="bluetooth-quiet">Stop advertising</button></div><p class="notice">Finish discovery before changing radio state. Disabling Bluetooth disconnects its peers; the WebUI remains on Wi-Fi.</p>');
    $('#content').prepend(controls);
    controls.insertAdjacentHTML('beforeend',panel('Advertisement monitor','Inspect nearby BLE advertisement payloads','<div class="toolbar"><button id="bluetooth-monitor">Listen to advertisements</button><button id="bluetooth-exposure">Exposure beacons</button></div>'));
    controls.insertAdjacentHTML('beforeend',panel('BLE indicators','Inspect matches from the native detectors','<div class="toolbar"><button id="bluetooth-trackers">Tracker indicators</button><button id="bluetooth-skimmers">Suspicious modules</button></div>'));
    for(const [id,kind] of [['bluetooth-trackers',0],['bluetooth-skimmers',1]])$('#'+id).onclick=()=>run(async()=>{await prepareBluetoothTool();await showBleDetector(link,kind);if(page==='bluetooth'){$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await readBluetoothIdentity();}});
    $('#bluetooth-monitor').onclick=()=>run(async()=>{await prepareBluetoothTool();await showBleMonitor(link);if(page==='bluetooth'){$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await readBluetoothIdentity();}});
    $('#bluetooth-exposure').onclick=()=>run(async()=>{await prepareBluetoothTool();await showBleMonitor(link,true);if(page==='bluetooth'){$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await readBluetoothIdentity();}});
    controls.insertAdjacentHTML('beforeend',panel('Bluetooth input','Pair Highboy as an input device','<div class="toolbar"><button id="bluetooth-mouse">Bluetooth mouse</button><button id="bluetooth-keyboard">Bluetooth keyboard</button></div><p class="muted">Control movement, clicks and scrolling through the paired Bluetooth host.</p>'));
    $('#bluetooth-keyboard').onclick=()=>run(async()=>{
      await prepareBluetoothTool();await showKeyboard(link);
      if(page==='bluetooth'){$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await readBluetoothIdentity();}
    });
    $('#bluetooth-mouse').onclick=()=>run(async()=>{
      await prepareBluetoothTool();await showMouse(link,1);
      if(page==='bluetooth'){$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await readBluetoothIdentity();}
    });
    controls.insertAdjacentHTML('beforeend',panel('Advertising preferences','Saved with the Highboy settings · current radio session is unchanged','<form id="bluetooth-config" class="form"><label>Advertised name<input id="bluetooth-name" disabled autocomplete="off"></label><label>Maximum connections<select id="bluetooth-peers" disabled></select></label><label><input type="checkbox" id="bluetooth-visible" disabled>Visible when Bluetooth starts</label><p id="bluetooth-config-status" role="status">Reading settings…</p><div class="toolbar"><button id="bluetooth-config-save" disabled>Save preferences</button><button type="button" id="bluetooth-config-reload">Reload preferences</button></div></form>'));
    let limits=null,isSavingConfig=false;
    const loadConfig=async()=>{
      const config=await readBluetoothPreset(link);if(!controls.isConnected)return;limits=config;
      $('#bluetooth-visible').checked=config.advertising;$('#bluetooth-visible').disabled=false;
      $('#bluetooth-name').value=config.name;$('#bluetooth-name').disabled=false;
      const peers=$('#bluetooth-peers');peers.replaceChildren();
      for(let value=1;value<=config.peerLimit;value++){const option=document.createElement('option');option.value=value;option.textContent=String(value);peers.append(option);}
      peers.value=config.maxPeers;peers.disabled=false;$('#bluetooth-config-save').disabled=false;
      $('#bluetooth-config-status').textContent=`Name limit: ${config.nameLimit} UTF-8 bytes.`;
    };
    $('#bluetooth-config-reload').onclick=()=>{if(!isSavingConfig)return runInteractive(loadConfig);};
    $('#bluetooth-config').onsubmit=event=>{
      event.preventDefault();if(!limits||isSavingConfig)return;
      return runInteractive(async()=>{
        isSavingConfig=true;
        const saveButton=$('#bluetooth-config-save'),reloadButton=$('#bluetooth-config-reload');
        saveButton.disabled=true;reloadButton.disabled=true;
        $('#bluetooth-config-status').textContent='Saving Highboy preferences…';
        try{
          if(survey)throw new Error('Finish discovery before saving Bluetooth preferences.');
          const saved=await saveBluetoothPreset(link,{name:$('#bluetooth-name').value,maxPeers:Number($('#bluetooth-peers').value),advertising:$('#bluetooth-visible').checked},limits,{isCancelled:()=>!controls.isConnected});
          if(!saved)return;
          await loadConfig();if(!controls.isConnected)return;
          $('#bluetooth-config-status').textContent='Saved to Highboy settings. The current radio session was not changed.';
        }catch(error){
          if(controls.isConnected)$('#bluetooth-config-status').textContent=error.message;
          throw error;
        }finally{
          isSavingConfig=false;
          if(controls.isConnected){saveButton.disabled=false;reloadButton.disabled=false;}
        }
      });
    };
    $('#bluetooth-refresh').onclick=()=>runInteractive(readBluetoothIdentity);
    for(const [selector,op,message] of [['#bluetooth-start',0x56,'Bluetooth enabled'],['#bluetooth-stop',0x57,'Bluetooth disabled'],['#bluetooth-advertise',0x59,'Bluetooth advertising started'],['#bluetooth-quiet',0x5a,'Bluetooth advertising stopped']]){
      $(selector).onclick=()=>runInteractive(async()=>{
        if(survey)throw new Error('Stop discovery and wait for this pass to finish first.');
        await link.command(2,op);await readBluetoothIdentity();
      },message);
    }
    if(link.connected)void run(async()=>{await readBluetoothIdentity();await loadConfig();});
    else $('#bluetooth-config-status').textContent='Connect Highboy to read advertising preferences.';
  }
  $('#radio-scan').onclick=()=>startSurvey(wifi);
  $('#radio-scan-stop').onclick=()=>{if(survey){const stopped=survey.stopAfterPass();$('#radio-scan-stop').disabled=true;$('#scan-status').textContent=stopped?'Survey stopped':'Finishing this pass…';if(stopped){disposeSurvey();$('#radio-scan').disabled=false;}}};
  if(wifi){
    $('#wifi-identity').onclick=()=>runInteractive(readWifiIdentity);
    $('#wifi-port-archives').onclick=()=>runInteractive(()=>showPortArchives(link));
    $('#wifi-monitor').onclick=()=>runInteractive(async()=>{if(survey&&!survey.stopAfterPass())throw new Error('Finishing the current survey pass. Open Packet monitor again when it completes.');disposeSurvey();$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await stopRadio();await showWifiMonitor(link);});
    $('#wifi-sd-capture').onclick=()=>runInteractive(async()=>{if(survey&&!survey.stopAfterPass())throw new Error('Finishing the current survey pass. Open Capture to microSD again when it completes.');disposeSurvey();$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await stopRadio();const folder=await showWifiSdCapture(link);if(folder&&link.connected){filePath=folder;fileOffset=0;filePages=[];page='folder';render();await loadFiles();}});
    $('#wifi-port-scanner').onclick=()=>runInteractive(async()=>{if(survey&&!survey.stopAfterPass())throw new Error('Finishing the current survey pass. Open Port scanner again when it completes.');disposeSurvey();$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;await stopRadio();await showPortScanner(link);});
    $('#wifi-saved').onclick=()=>runInteractive(()=>showSavedNetworks());
    $('#wifi-hotspot-settings').onclick=()=>runInteractive(()=>showHotspotSettings(link));
    $('#wifi-region').onclick=()=>runInteractive(()=>showWiFiRegion(link));
    $('#wifi-ethernet').onclick=()=>runInteractive(()=>showEthernetSharing(link));
    $('#wifi-disconnect').onclick=()=>runInteractive(async()=>{await link.command(1,0x12);await readWifiIdentity();},'Wi-Fi uplink disconnected; Highboy hotspot remains available');
    if(link.connected){void run(readWifiIdentity);startSurvey(true);}
  }
}
async function showSavedNetworks(){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog network-dialog';
 dialog.innerHTML='<form method="dialog" class="form"><h2>Saved networks</h2><p class="muted">Credentials stored on Highboy. Passwords stay on the device.</p><div class="capture-list" id="saved-network-list"></div><p id="saved-network-status" role="status"></p><div class="toolbar"><button type="button" id="saved-network-prev" disabled>← Previous</button><button type="button" id="saved-network-next" disabled>Next →</button><button type="button" id="saved-network-refresh">Refresh</button><button>Close</button></div></form>';
 const find=selector=>dialog.querySelector(selector);let offset=0,pages=[],loading=false;
 const epoch=connectionEpoch,origin=page;
 const current=()=>dialog.open&&link.connected&&connectionEpoch===epoch&&page===origin;
 const read=async()=>{
  if(!current())return;
  loading=true;find('#saved-network-prev').disabled=true;find('#saved-network-next').disabled=true;find('#saved-network-refresh').disabled=true;
  find('#saved-network-list').replaceChildren();find('#saved-network-status').textContent='Reading saved networks…';
  try{
   const result=await listSavedNetworks(link,offset);
   if(!current())return;
   for(const name of result.names){
    const row=document.createElement('div'),label=document.createElement('span'),remove=document.createElement('button');row.className='selected-file';label.textContent=name;remove.type='button';remove.textContent='Forget';
    remove.onclick=()=>{
     if(loading||busy||!current())return;
     void run(async()=>{
      if(!current())return;
      const accepted=await confirmAction(link,{title:'Forget saved network?',message:`Forget saved credentials for ${name}? This does not disconnect the current Wi-Fi connection.`,accept:'Forget network'});
      if(!accepted||!current()||!Array.from(find('#saved-network-list').children).includes(row))return;
      loading=true;remove.disabled=true;find('#saved-network-status').textContent='Removing saved credentials…';
      try{
       await forgetSavedNetwork(link,name);
       if(!current())return;
       record('Saved Wi-Fi credentials removed');
       if(current()){offset=0;pages=[];await read();}
      }catch(error){if(current())find('#saved-network-status').textContent=error.message;throw error;}
      finally{loading=false;remove.disabled=false;}
     });
    };
    row.append(label,remove);find('#saved-network-list').append(row);
   }
   find('#saved-network-status').textContent=result.names.length?`Showing ${offset+1}–${offset+result.names.length}`:'No saved networks on this page.';
   find('#saved-network-prev').disabled=!pages.length;find('#saved-network-next').disabled=!result.more;
   find('#saved-network-next').onclick=()=>{if(loading||busy)return;pages.push(offset);offset+=result.names.length;void load();};
  }catch(error){if(current())find('#saved-network-status').textContent=error.message;throw error;}
  finally{loading=false;find('#saved-network-refresh').disabled=false;find('#saved-network-prev').disabled=!pages.length;}
 };
 const load=()=>runInteractive(read);
 find('#saved-network-prev').onclick=()=>{if(!loading&&!busy&&pages.length){offset=pages.pop();void load();}};
 find('#saved-network-refresh').onclick=()=>{if(!loading&&!busy){offset=0;pages=[];void load();}};
 const disconnected=()=>{if(dialog.open)dialog.close();};
 link.addEventListener('disconnected',disconnected);
 dialog.addEventListener('close',()=>{link.removeEventListener('disconnected',disconnected);dialog.remove();});document.body.append(dialog);dialog.showModal();await read();
}
function startSurvey(wifi){
  if(!link.connected){notify('Connect to Highboy first.',true);return;}
  if(survey)return;
  const job=new RadioSurvey(link,{wifi,continuous:wifi});survey=job;
  $('#radio-scan').disabled=true;$('#radio-scan-stop').disabled=false;
  $('#scan-status').textContent=wifi?'Starting survey…':'Starting discovery…';
  const results=$('#radio-results');
  if(results.className==='empty')results.textContent='Waiting for the first results…';
  scheduleSurvey(job,0);
}
function scheduleSurvey(job,delay){surveyTimer=setTimeout(()=>void pollSurvey(job),delay);}
function resetSurveyTable(wifi){
 const table=document.createElement('table');table.className='file-list';
 const head=document.createElement('thead'),row=document.createElement('tr');
 const titles=wifi?['Network / BSSID','Signal','Channel','Security','Features','']:['Device / address','Signal','Address type','Services',''];
 for(const title of titles){const cell=document.createElement('th');cell.textContent=title;row.append(cell);}head.append(row);table.append(head);
 const body=document.createElement('tbody');body.id='survey-rows';table.append(body);
 $('#radio-results').className='table-wrap';$('#radio-results').replaceChildren(table);
}
async function prepareBluetoothTool(){
 if(survey&&!survey.stopAfterPass())throw new Error('Finishing Bluetooth discovery. Open this tool again after the current pass completes.');
 disposeSurvey();await stopRadio();
}
function appendSurveyRecord(job,data){
 const values=job.wifi?parseWifi(data):parseBluetooth(data),row=document.createElement('tr');
 for(const value of values){const cell=document.createElement('td');cell.textContent=value;row.append(cell);}
 if(job.wifi){const cell=document.createElement('td'),button=document.createElement('button');button.textContent='Inspect / connect';button.onclick=()=>showNetwork(data,values);cell.append(button);row.append(cell);}
  else {
   const cell=document.createElement('td'),table=$('#survey-rows'),epoch=connectionEpoch;
   const current=()=>page==='bluetooth'&&link.connected&&epoch===connectionEpoch&&row.isConnected&&$('#survey-rows')===table;
   for(const [label,open] of [['Explore GATT',showGatt],['Track signal',showTracker]]){
     const button=document.createElement('button');button.textContent=label;
     button.onclick=()=>run(async()=>{
       if(!current())return;
       await prepareBluetoothTool();if(!current())return;
       await open(link,data);if(!current())return;
       $('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;
     });cell.append(button);
   }
   row.append(cell);
 }
 $('#survey-rows').append(row);
}
async function pollSurvey(job){
 if(job!==survey || job.cancelled || !link.connected)return;
 if(busy || document.querySelector('dialog[open]')){scheduleSurvey(job,200);return;}
 let delay=400;
 await run(async()=>{
   try{
     const event=await job.step();if(job!==survey || job.cancelled)return;
     const finishing=job.wifi&&!job.continuous;
     if(event.phase==='scanning')$('#scan-status').textContent=finishing?'Finishing this pass…':'Scanning…';
     else if(event.phase==='reading'){
       $('#scan-status').textContent=(finishing?'Finishing this pass · ':'')+(event.count?`Reading 0 / ${event.count}`:'Preparing results…');
     }else if(event.phase==='record'){
       if(event.index===0)resetSurveyTable(job.wifi);
       appendSurveyRecord(job,event.record);$('#scan-status').textContent=(finishing?'Finishing this pass · ':'')+`${event.index+1} / ${event.count} results`;delay=20;
     }else if(event.phase==='complete'){
       if(!event.count){$('#radio-results').className='empty';$('#radio-results').textContent='No results in this pass.';}
       $('#scan-status').textContent=`${event.count} ${job.wifi?'networks':'devices'}${event.repeat?' · next pass in 3 seconds':''}`;
       record(`${job.wifi?'Wi-Fi':'Bluetooth'} scan completed: ${event.count} results`);
       if(!event.repeat){disposeSurvey();$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;if(!job.wifi)await readBluetoothIdentity();}else delay=3000;
     }
   }catch(error){if(job!==survey || job.cancelled)return;disposeSurvey();$('#scan-status').textContent=error.message;$('#radio-scan').disabled=false;$('#radio-scan-stop').disabled=true;throw error;}
 });
 if(job===survey && !job.cancelled)scheduleSurvey(job,delay);
}
async function readBluetoothIdentity(){
 const target=$('#bluetooth-identity');
 if(page!=='bluetooth'||!link.connected||!target)return;
 const info=parseBluetoothIdentity(await link.command(2,0x53));
 if(page!=='bluetooth'||!link.connected||$('#bluetooth-identity')!==target)return;
 diagnosticRows('#bluetooth-identity',[['Radio',info.running?'Enabled':'Disabled'],['Stack',info.initialized?'Initialized':'Stopped'],['Address',info.mac],['Connected peers',String(info.connections)]]);
 $('#bluetooth-start').disabled=info.running;
 $('#bluetooth-stop').disabled=!info.initialized;
 $('#bluetooth-advertise').disabled=!info.running;
 $('#bluetooth-quiet').disabled=!info.running;
 state.bluetooth=info.running?'Active':'Off';
}
async function readWifiIdentity(){
 const station=$('#wifi-station'),hotspot=$('#wifi-hotspot');
 const current=()=>page==='wifi'&&link.connected&&station&&hotspot&&$('#wifi-station')===station&&$('#wifi-hotspot')===hotspot;
 if(!current())return;
 for(const [iface,selector,label] of [[0,'#wifi-station','Uplink'],[1,'#wifi-hotspot','Highboy hotspot']]){
   const info=parseWifiIdentity(await link.command(1,0x4f,Uint8Array.of(iface)));
   if(!current())return;
   const rows=[[label,info.ip==='0.0.0.0'?'No IPv4 address':info.ip],['MAC',info.mac],['Netmask',info.netmask],['Gateway',info.gateway]];
   if(iface===1){
     const ap=parseHotspotStatus(await link.command(1,0x65));if(!current())return;
     rows.unshift(['Network name',ap.ssid||'Not configured'],['Security',ap.security],['Configured channel',ap.channel||'Automatic'],['Client limit',ap.maxClients],['Hidden network',ap.hidden?'Yes':'No']);
   }
   diagnosticRows(selector,rows);
 }
}
function disconnectSurvey(){
 disposeSurvey();
 if(page!=='wifi'&&page!=='bluetooth')return;
 const start=$('#radio-scan'),stop=$('#radio-scan-stop'),status=$('#scan-status'),results=$('#radio-results');
 if(start)start.disabled=true;
 if(stop)stop.disabled=true;
 if(status)status.textContent='Disconnected. Reconnect to start a new scan.';
 if(results){results.className='empty';results.textContent='Results cleared because the Companion session ended.';}
}
link.addEventListener('disconnected',disconnectSurvey);

function showNetwork(data,values){
  const dialog=document.createElement('dialog');dialog.className='editor-dialog network-dialog';
  dialog.innerHTML='<h2>Network details</h2><dl class="details"></dl><form class="form"><label>Password<input type="password" autocomplete="off" maxlength="64"></label><p class="notice">Connecting an uplink can move the hotspot to its channel. If interrupted, reconnect to the Highboy hotspot at the same address.</p><div class="toolbar"><button class="primary" type="submit">Connect</button><button type="button" data-saved>Use saved password</button><button type="button" data-check>Check uplink</button><button type="button" data-reconnect hidden>Reconnect panel</button><button type="button" data-close>Close</button></div><p data-status role="status"></p></form>';
  const fields=['Network / BSSID','Signal','Channel','Security','Features'];
  for(let i=0;i<fields.length;i++){const row=document.createElement('div'),term=document.createElement('dt'),description=document.createElement('dd');term.textContent=fields[i];description.textContent=values[i];row.append(term,description);dialog.querySelector('dl').append(row);}
  const epoch=connectionEpoch,status=dialog.querySelector('[data-status]');
  const current=()=>dialog.isConnected&&epoch===connectionEpoch&&link.connected;
  let working=false,submitted=false;
  const controls=()=>{
    for(const selector of ['button[type="submit"]','[data-saved]','[data-check]'])dialog.querySelector(selector).disabled=working||!current();
    dialog.querySelector('[data-reconnect]').hidden=current();
  };
  const interrupted=()=>{
    if(!dialog.isConnected)return;
    dialog.querySelector('input').value='';controls();
    status.textContent=submitted?'WebUI connection interrupted while requesting Wi-Fi. Highboy may have changed hotspot channel; the connection result is not confirmed. Rejoin the Highboy hotspot, reconnect the panel, then check the uplink before retrying.':'Companion disconnected. Reconnect the panel before using these controls.';
  };
  const perform=work=>{
    if(working)return;
    return runInteractive(async()=>{
      if(!current()){interrupted();return;}
      working=true;controls();
      try{await work();}
      catch(error){if(dialog.isConnected){if(current())status.textContent=error.message;else interrupted();}}
      finally{working=false;if(dialog.isConnected)controls();}
    });
  };
  const connect=saved=>perform(async()=>{
    const pass=encode(dialog.querySelector('input').value);if(pass.length>64)throw new Error('Password exceeds 64 bytes.');
    const payload=new Uint8Array(saved?32:96);payload.set(data.slice(16,48));if(!saved)payload.set(pass,32);
    dialog.querySelector('input').value='';submitted=true;
    status.textContent='Requesting Wi-Fi connection. The hotspot may change channel; this panel may need to reconnect.';
    try{await link.command(1,0x11,payload);}finally{pass.fill(0);payload.fill(0);}
    if(!current())return;
    status.textContent='Connection request accepted. Use Check uplink to read the current address; an accepted request does not confirm association.';
    record('Wi-Fi connection requested');
  });
  dialog.querySelector('form').onsubmit=event=>{event.preventDefault();return connect(false);};
  dialog.querySelector('[data-saved]').onclick=()=>connect(true);
  dialog.querySelector('[data-check]').onclick=()=>perform(async()=>{
    status.textContent='Reading current uplink…';
    const info=parseWifiIdentity(await link.command(1,0x4f,Uint8Array.of(0)));
    if(!current())return;
    status.textContent=info.ip==='0.0.0.0'?'No uplink IPv4 address yet. Wait, then check again.':'Current uplink: '+info.ip+' · Gateway: '+info.gateway+'. This reports the current interface, not the selected network identity.';
  });
  dialog.querySelector('[data-reconnect]').onclick=()=>{dialog.close();if(!link.connected)$('#connect').onclick();};
  dialog.querySelector('[data-close]').onclick=()=>dialog.close();
  link.addEventListener('disconnected',interrupted);
  dialog.addEventListener('close',()=>{link.removeEventListener('disconnected',interrupted);dialog.querySelector('input').value='';dialog.remove();});
  document.body.append(dialog);dialog.showModal();controls();
}

function renderUpdate(){
  $('#content').innerHTML=panel('Firmware update','Download, verify and install using the Highboy OTA service',`<form id="update-form" class="form"><label>Update server<input id="update-server" disabled autocomplete="off" spellcheck="false" placeholder="ota.highboy.com.br or 192.168.1.10:8000" required maxlength="223"></label><label>Download connection<select id="update-route" disabled><option value="0">Wi-Fi</option><option value="1">USB Ethernet</option></select></label><div class="toolbar"><button class="primary" type="submit" disabled>Check for updates</button><button type="button" id="update-download" disabled>Download & verify</button><button type="button" id="update-install" disabled>Install update</button><button type="button" id="update-cancel" disabled>Cancel</button></div></form><div class="update-status"><button type="button" id="update-refresh">Refresh status</button><h3 id="update-title">Reading update status</h3><p id="update-message">Keep Highboy powered throughout the update.</p><progress id="update-progress" max="100" value="0"></progress><p id="update-bytes"></p><p id="update-version"></p></div>`);
  $('#update-server').value=savedUpdateHost;
  const form=$('#update-form'),epoch=connectionEpoch;
  const current=()=>page==='update'&&link.connected&&epoch===connectionEpoch&&$('#update-form')===form;
  const command=async(op,payload)=>{
    if(!current())return false;
    try{await link.command(0,op,payload);}
    catch(error){if(current())throw error;}
    return current();
  };
  const start=action=>run(async()=>{
    if(!current())return;
    const server=$('#update-server').value.trim();if(!server)throw new Error('Enter the update server.');
    if(action===2&&!await confirmAction(link,{title:'Install verified update?',message:'Highboy and its network connection may restart. Keep external power connected.',accept:'Install update'}))return;
    if(!current())return;
    savedUpdateHost=server;
    if(!await command(0x5a,concat(Uint8Array.of(action,Number($('#update-route').value)),encode(server))))return;
    await readUpdate();
    if(current()&&action===2)notify('Installation started. If the connection closes, wait for Highboy to restart before reconnecting.');
  });
  $('#update-form').onsubmit=event=>{event.preventDefault();void start(0);};
  $('#update-download').onclick=()=>start(1);$('#update-install').onclick=()=>start(2);
  $('#update-cancel').onclick=()=>run(async()=>{if(await command(0x5c))await readUpdate();});
  $('#update-refresh').onclick=()=>run(async()=>{if(current())await readUpdate();});
  if(link.connected)void run(readUpdate);
}
async function readUpdate(){
  const title=$('#update-title'),epoch=connectionEpoch;
  const current=()=>page==='update'&&link.connected&&epoch===connectionEpoch&&$('#update-title')===title;
  if(!title||!current())return;
  const unavailable=message=>{
    for(const id of ['#update-download','#update-install','#update-cancel','#update-form button[type="submit"]','#update-server','#update-route'])$(id).disabled=true;
    title.textContent='Update status unavailable';
    $('#update-message').textContent=message;
  };
  let data;
  try{data=await link.command(0,0x5b);}
  catch(error){
    if(!current())return;
    unavailable('Could not query Highboy. An update may still be running; keep power connected and use Refresh status after reconnecting.');
    throw error;
  }
  if(!current())return;
  if(data.length<13||data.length!==13+data[11]+data[12]||data[0]>13||(data[1]&~7)!==0||data[2]>100||data[11]>31||data[12]>111){
    unavailable('Highboy returned an invalid update status. Use Refresh status before continuing.');
    throw new Error('Invalid updater status.');
  }
  if(page!=='update')return;
  const names=['Ready to check','Checking update','Update available','Downloading & verifying','Ready to install','Updating C5','Waiting for C5','Updating P4','Update failed','Cancelled','Backing up','Migrating partitions','Already up to date','Newer firmware installed'];
  const status=data[0],isBusy=!!(data[1]&1),view=new DataView(data.buffer,data.byteOffset,data.byteLength);
  $('#update-title').textContent=names[status]||'Updating';
  $('#update-message').textContent=decode(data.slice(13+data[11]));
  $('#update-version').textContent=data[11]?'Firmware '+decode(data.slice(13,13+data[11])):'';
  $('#update-progress').value=Math.min(100,data[2]);
  $('#update-bytes').textContent=`${data[2]}% · ${view.getUint32(3,true).toLocaleString()} / ${view.getUint32(7,true).toLocaleString()} bytes`;
  $('#update-download').disabled=isBusy||status!==2;$('#update-install').disabled=isBusy||status!==4;
  $('#update-cancel').disabled=!isBusy;
  $('#update-form button[type="submit"]').disabled=isBusy;
  $('#update-server').disabled=isBusy;$('#update-route').disabled=isBusy;
}

render();

if (location.hash) history.replaceState(null, '', location.pathname);
$('#pair-dialog').hidden = false;
$('#pair-user').focus();
