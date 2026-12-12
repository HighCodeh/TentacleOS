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


import {NfcProtocolSession,nfcReadEmulation,nfcReadTypes,nfcFileTypes} from './nfc_protocol.mjs';

const POLL_MS=700,STOP_RETRY_MS=150,STOP_WAIT_MS=8000;
import {pickFile} from './file_picker.mjs';
export async function showNfcProtocol(link,fileMode=false,savedCard=null,classicWrite=false,fileSelection=null){
 const cardMode=savedCard!==null,cardV=cardMode&&[5,11].includes(savedCard.record?.[33]);
 const types=classicWrite?['Raw 1 KiB dump','NDEF text']:fileMode?nfcFileTypes:nfcReadTypes;let selectedFile=fileSelection?{name:fileSelection.name}:null;
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-protocol-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2 data-title>Read NFC tag</h2><p class="muted" data-subtitle>Native protocol readers · Highboy NFC antenna</p></div></div><label><span data-type-label>Tag technology</span><select data-type>'+types.map((name,index)=>`<option value="${index}">${name}</option>`).join('')+'</select></label><p class="notice" data-notice>Hold the tag near Highboy. Reading does not modify it.</p><div class="selected-file" data-file hidden><span data-filename>No profile selected</span><button data-browse>Choose saved profile</button></div><section data-auth hidden><label>Optional read key (32 hex characters)<input data-key type="password" autocomplete="off" spellcheck="false" maxlength="32"></label><label class="check" data-secure-label><input data-secure type="checkbox"> Ultralight AES secure read</label><p class="muted">Used only for this read. Leave blank for unauthenticated reading.</p></section><section data-slix-auth hidden><h3>SLIX session passwords</h3><p class="muted">Optional: eight hex characters per password. Authenticates this read without changing card passwords. Highboy saves a capture including supplied passwords. Clear removes only the values below.</p><div class="form-row"><label>Read<input data-slix-key-0 type="password" autocomplete="off" spellcheck="false" maxlength="8"></label><label>Write<input data-slix-key-1 type="password" autocomplete="off" spellcheck="false" maxlength="8"></label><label>Privacy<input data-slix-key-2 type="password" autocomplete="off" spellcheck="false" maxlength="8"></label><label>Destroy authentication<input data-slix-key-3 type="password" autocomplete="off" spellcheck="false" maxlength="8"></label><label>EAS / AFI<input data-slix-key-4 type="password" autocomplete="off" spellcheck="false" maxlength="8"></label></div><button data-slix-clear>Clear passwords</button></section><section data-classic-write hidden><label data-classic-text-label hidden>NDEF text<textarea data-classic-text rows="4" maxlength="512" spellcheck="false"></textarea></label><p class="muted" data-classic-size></p><label class="check"><input type="checkbox" data-classic-confirm>Replace ordinary data blocks on the card at the antenna</label></section><div class="toolbar"><button data-start class="primary">Read tag</button><button data-emulate hidden disabled>Emulate loaded profile</button><button data-stop disabled>Stop</button><button data-refresh disabled>Refresh</button></div><section data-mutable-section hidden><label class="check"><input type="checkbox" data-mutable>Allow changes to this emulation session</label><p class="muted">The original stays unchanged. Stop emulation to save a separate copy.</p></section><button data-save-session hidden>Save session copy</button><section data-aes-write-section hidden><label class="check"><input type="checkbox" data-aes-copy-key>Also replace DataProtKey with the saved key</label><label class="check"><input type="checkbox" data-aes-confirm>Write the loaded AES data to the physical tag</label><p class="muted">Ultralight AES profiles only. UID, locks and configuration stay unchanged. Key copying requires a known saved key. Read the tag afterward to verify; stopping can leave a partial write.</p><button data-aes-write disabled>Write Ultralight AES</button></section><section data-slix-write-section hidden><label class="check"><input type="checkbox" data-slix-confirm>Restore saved data blocks to the matching SLIX card</label><p class="muted">UID and memory size must match. Locked blocks are not changed; keys, locks and counter stay unchanged. Stopping may leave a partial restore.</p><button data-slix-write disabled>Restore and verify SLIX</button></section><section data-st-write-section hidden><label>Block (hex)<input data-st-block maxlength="2" placeholder="00" spellcheck="false"></label><label>Four bytes (hex)<input data-st-bytes maxlength="8" placeholder="00000000" spellcheck="false"></label><label class="check"><input type="checkbox" data-st-confirm>Write this block to the ST25TB card just read</label><p class="muted">Highboy checks the UID and reads the block back. Rescan afterward to save updated memory.</p><button data-st-write disabled>Write and verify block</button></section><section data-plus-write-section hidden><label>Plus write transport<select data-plus-transport><option value="encrypted">Encrypted</option><option value="plain">Plain authenticated</option></select></label><label class="check"><input type="checkbox" data-plus-confirm>Write saved ordinary blocks to the physical Plus card</label><p class="muted">UID, sector trailers and keys stay unchanged. Stopping can leave a partial write; read the card afterward to verify.</p><button data-plus-write disabled>Write Plus card</button></section><section data-write-section hidden><label class="check"><input type="checkbox" data-write-confirm>Replace the NDEF message on the physical Type 4 tag at the antenna</label><button data-write disabled>Write and verify NDEF</button></section><h3 data-heading>No capture yet</h3><ul data-lines class="capture-list"></ul><section data-detail hidden><div class="toolbar" data-page-nav hidden><button data-prev disabled>Previous</button><span data-page-label></span><button data-next disabled>Next</button></div><pre data-page-text class="protocol-details"></pre><button data-details>Load details</button></section><p data-status role="status">Ready. Choose the tag technology before starting.</p><div class="dialog-actions"><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector),status=$('[data-status]');
 let session=new NfcProtocolSession(link),busy=false,closing=false,disposed=false,timer=null,terminalDuringClose=null,finish,detailPage=0,detailCount=0,hasDetails=false,canEmulate=false;
 if(fileMode){$('[data-title]').textContent='Load saved NFC profile';$('[data-subtitle]').textContent='Saved profiles · microSD';$('[data-notice]').textContent='Loads a selected microSD profile using the native decoder. Some native loaders also save an archive copy. Loading does not activate the radio. NFC-V profiles use read-only emulation and preserve the source file. Emulate starts the native listener; DESFire and NTAG4xx expose identity only. Type 4 NDEF writing is a separate confirmed action; cancellation can leave the tag partially written.';$('[data-file]').hidden=false;$('[data-emulate]').hidden=false;$('[data-start]').textContent='Load profile';}
 if(cardMode){status.textContent='Ready to load this saved card.';$('[data-heading]').textContent='No profile loaded';$('[data-title]').textContent=savedCard.name||'Saved NFC card';$('[data-subtitle]').textContent=(cardV?'NFC-V / SLIX':'Texkom')+' · Highboy library';$('[data-type]').value='8';$('[data-type]').parentElement?.setAttribute('hidden','');$('[data-start]').textContent='Load saved card';}
 if(classicWrite){status.textContent='Choose a dump or enter text, then confirm the write.';$('[data-type-label]').textContent='Write source';$('[data-title]').textContent='Write Classic 1K';$('[data-subtitle]').textContent='Saved dump or NDEF text · verified data writes';$('[data-start]').textContent='Write and verify';$('[data-browse]').textContent='Choose 1 KiB dump';$('[data-heading]').textContent='Ready to write';}
 const done=new Promise(resolve=>finish=resolve);
 const clear=()=>{if(timer!==null)clearTimeout(timer);timer=null;};
 const slixFields=Array.from({length:5},(_,index)=>$('[data-slix-key-'+index+']'));
 const clearSlix=()=>{for(const field of slixFields)field.value='';};
 clearSlix();$('[data-slix-clear]').onclick=clearSlix;
 const clearKey=()=>{$('[data-key]').value='';$('[data-secure]').checked=false;clearSlix();};
 $('[data-type]').onchange=()=>{clearKey();$('[data-classic-confirm]').checked=false;canEmulate=false;refresh();};
 $('[data-classic-text]').oninput=()=>{$('[data-classic-confirm]').checked=false;refresh();};
 $('[data-classic-confirm]').onchange=()=>refresh();
 $('[data-write-confirm]').onchange=()=>refresh();
 $('[data-plus-confirm]').onchange=()=>refresh();
 $('[data-plus-transport]').onchange=()=>{$('[data-plus-confirm]').checked=false;refresh();};
 for(const field of ['[data-st-block]','[data-st-bytes]'])$(field).oninput=()=>{$('[data-st-confirm]').checked=false;refresh();};
 $('[data-st-confirm]').onchange=()=>refresh();
 $('[data-slix-confirm]').onchange=()=>refresh();
 $('[data-aes-confirm]').onchange=()=>refresh();
 $('[data-aes-copy-key]').onchange=()=>{$('[data-aes-confirm]').checked=false;refresh();};
 const refresh=()=>{
  const type=Number($('[data-type]').value);
  $('[data-notice]').textContent=cardMode?(cardV?'Load the saved NFC-V memory, then start read-only emulation. Loading alone does not activate the radio.':'Load the saved Texkom frame, then start emulation. Loading alone does not activate the radio.'):fileMode?
   (type===7?'Load a MIFARE Plus SL3 profile. Replay exposes only saved blocks and keys. Session changes are optional and can be saved as a separate copy after stopping.':type===6?'Load a complete Classic .nfc profile or a 1 KiB binary dump. Emulation uses a session copy; the source file is preserved.':type===5?'Load an NFC-V / SLIX profile. Emulation starts read-only. Enable session changes to save a separate copy after stopping.':
    type===4?'Load a Type 4 profile to emulate or write NDEF. Writing requires confirmation; cancellation can leave a partial write.':
    [1,3].includes(type)?'Load a saved profile. Emulation reproduces identity only. The loader also saves an archive copy.':
    type===0?'Load an Ultralight / NTAG profile. Supported session changes are saved automatically to a new file when emulation stops; restricted profiles remain read-only.':
    'Load a saved profile before emulation. Some formats also save an archive copy.'):
   ([4,7].includes(type)?'Hold the tag near Highboy. After reading, emulation reproduces identity only.':
    'Hold the tag near Highboy. Reading does not modify it.');
  $('[data-auth]').hidden=cardMode||fileMode||![0,3,9].includes(type);
  $('[data-slix-auth]').hidden=cardMode||fileMode||classicWrite||type!==6;
  for(const field of slixFields)field.disabled=busy||closing||session.used;
  $('[data-slix-clear]').disabled=busy||closing||session.used;
  $('[data-secure-label]').hidden=type!==0;
  $('[data-key]').disabled=busy||closing||session.used;
  $('[data-secure]').disabled=busy||closing||session.used;
  $('[data-start]').disabled=busy||closing||session.used||!link.connected||(fileMode&&!selectedFile);
  $('[data-aes-write-section]').hidden=!fileMode||session.operation!==10||!canEmulate;
  for(const field of ['[data-aes-confirm]','[data-aes-copy-key]'])$(field).disabled=busy||closing||session.used;
  $('[data-aes-write]').disabled=busy||closing||session.used||!canEmulate||session.operation!==10||!$('[data-aes-confirm]').checked||!link.connected;
  $('[data-slix-write-section]').hidden=!fileMode||session.operation!==23||!canEmulate;
  $('[data-slix-confirm]').disabled=busy||closing||session.used;
  $('[data-slix-write]').disabled=busy||closing||session.used||!canEmulate||session.operation!==23||!$('[data-slix-confirm]').checked||!link.connected;
  const canWriteSt=!fileMode&&!cardMode&&session.operation===5&&session.completed;
  $('[data-st-write-section]').hidden=!canWriteSt;
  for(const field of ['[data-st-block]','[data-st-bytes]','[data-st-confirm]'])$(field).disabled=busy||closing||session.used;
  $('[data-st-write]').disabled=busy||closing||session.used||!canWriteSt||!$('[data-st-confirm]').checked||!link.connected;
  $('[data-plus-write-section]').hidden=!fileMode||session.operation!==27||!canEmulate;
  $('[data-plus-confirm]').disabled=busy||closing||session.used;
  $('[data-plus-transport]').disabled=busy||closing||session.used;
  $('[data-plus-write]').disabled=busy||closing||session.used||!canEmulate||session.operation!==27||!$('[data-plus-confirm]').checked||!link.connected;
  $('[data-mutable-section]').hidden=!fileMode||![23,27].includes(session.operation)||!canEmulate;
  $('[data-mutable]').disabled=busy||closing||session.used;
  $('[data-save-session]').hidden=!(([29,40].includes(session.operation)&&session.state===4)||([30,41].includes(session.operation)&&[3,4].includes(session.state)));
  const classicResult=(session.operation===42&&[2,3,4].includes(session.state))||(session.operation===43&&[3,4].includes(session.state));
  if(classicResult)$('[data-save-session]').hidden=false;
  $('[data-save-session]').textContent=classicResult?'Save Classic capture':'Save session copy';
  $('[data-save-session]').disabled=busy||closing||session.used||!link.connected;
  $('[data-write-section]').hidden=!fileMode||session.operation!==14||!canEmulate;
  $('[data-write]').disabled=busy||closing||session.used||!canEmulate||session.operation!==14||!$('[data-write-confirm]').checked||!link.connected;
  $('[data-write-confirm]').disabled=busy||closing||session.used;
  $('[data-emulate]').hidden=!fileMode&&!canEmulate;
  $('[data-emulate]').textContent=[4,7,11,13].includes(session.operation)?'Emulate identity only':(fileMode||cardMode)?'Emulate loaded profile':'Emulate this read';
  $('[data-emulate]').disabled=busy||closing||session.used||!canEmulate||!link.connected;
  $('[data-browse]').hidden=!!fileSelection;
  $('[data-browse]').disabled=busy||closing||session.used||!link.connected;
  $('[data-type]').disabled=!!fileSelection||cardMode||busy||closing||session.used;
  $('[data-stop]').disabled=busy||closing||!session.used||!link.connected;
  $('[data-refresh]').disabled=busy||closing||!session.ticket||session.closing||!link.connected;
  $('[data-close]').disabled=closing;
  $('[data-detail]').hidden=!hasDetails;
  $('[data-details]').disabled=busy||closing||!hasDetails||!link.connected;
  $('[data-page-nav]').hidden=detailCount===0;
  $('[data-prev]').disabled=busy||closing||!detailCount||detailPage===0||!link.connected;
  $('[data-next]').disabled=busy||closing||!detailCount||detailPage+1>=detailCount||!link.connected;
  if(classicWrite){
   const isText=type===1,length=new TextEncoder().encode($('[data-classic-text]').value).length;
   $('[data-notice]').textContent='Writes ordinary Classic 1K data blocks and verifies them by reading back. UID, keys and sector trailers stay unchanged. Keep the card at the antenna; stopping can leave a partial write.';
   $('[data-auth]').hidden=true;$('[data-file]').hidden=isText;$('[data-emulate]').hidden=true;
   $('[data-classic-write]').hidden=false;$('[data-classic-text-label]').hidden=!isText;
   $('[data-classic-size]').textContent=isText?`${length} / 512 UTF-8 bytes`:'Select a raw 1,024-byte .bin dump from the microSD.';
   $('[data-classic-text]').disabled=busy||closing||session.used;
   $('[data-classic-confirm]').disabled=busy||closing||session.used;
   $('[data-start]').disabled=busy||closing||session.used||!link.connected||!$('[data-classic-confirm]').checked||(isText?length===0||length>512:!selectedFile);
  }

 };
 const fail=error=>{status.textContent=error.message;status.classList.add('error');};
 const paint=result=>{
  canEmulate=result.state===2&&(cardMode?result.operation===(cardV?39:24):fileMode?([23,25,27].includes(result.operation)||result.operation>=10&&result.operation<=14):nfcReadEmulation.has(result.operation));
  hasDetails=(result.state===2&&[3,4,7,11,12,13].includes(result.operation))||([42,43].includes(result.operation)&&[2,3,4].includes(result.state));
  $('[data-heading]').textContent=result.heading||([35,36].includes(result.operation)?'Ultralight AES write':result.operation===34?'SLIX restore':result.operation===33?'ST25TB block write':[31,32].includes(result.operation)?'Plus card write':result.operation===27?'Plus profile':[28,29].includes(result.operation)?'Plus emulation':[30,41].includes(result.operation)?'Session copy':result.operation===40?'NFC-V emulation':result.operation===25?'Classic profile':result.operation===26?'Classic emulation':result.operation===24?'Texkom profile':result.operation===23?'NFC-V / SLIX profile':result.operation===20?'Type 4 NDEF write':result.operation===21?'SLIX emulation':result.operation===22?'Texkom emulation':result.operation>=10?nfcFileTypes[(result.operation-10)%5]:nfcReadTypes[result.operation]);
  const list=$('[data-lines]');list.replaceChildren();
  for(const line of result.lines){const item=document.createElement('li');item.className='node-entry';item.textContent=line;list.append(item);}
  const states=result.operation===42?['Idle','Reading Classic blocks…','Capture complete — save to keep it','Capture failed — inspect any partial data','Capture stopped — partial data retained']:result.operation===43?['Idle','Saving Classic capture…','Classic capture saved','Save failed — retry available','Save cancelled']:[37,38].includes(result.operation)?['Idle','Writing and verifying Classic data…','Classic write verified','Classic write failed — check partial results','Classic write stopped — card may be partially written']:[35,36].includes(result.operation)?['Idle','Writing AES pages…','AES write complete — read tag to verify','AES write failed — read tag to verify','AES write stopped — tag may be partially written']:result.operation===34?['Idle','Restoring and verifying data…','SLIX data verified','SLIX restore failed','SLIX restore stopped — read card to verify']:result.operation===33?['Idle','Writing and checking block…','Block write verified','Block write failed','Block write stopped — read card to verify']:[31,32].includes(result.operation)?['Idle','Writing Plus blocks…','Plus write complete — read card to verify','Plus write failed — read card to verify','Plus write stopped — card may be partially written']:[30,41].includes(result.operation)?['Idle','Saving session copy…','Session copy saved','Save failed — retry available','Save cancelled']:result.operation===20?['Idle','Writing and verifying NDEF…','NDEF write verified','NDEF write failed','NDEF write cancelled']:result.operation>=15&&![23,24,25,27,39].includes(result.operation)?['Idle','Emulating profile…','Emulation ended','Emulation failed','Emulation stopped']:(fileMode||cardMode)?['Idle','Loading profile…','Profile loaded','Load failed','Load cancelled']:['Idle','Reading tag…','Read complete','Read failed','Read cancelled'];
  status.textContent=states[result.state]+(result.error?' · error 0x'+(result.error>>>0).toString(16):'');
  status.classList.toggle('error',result.state===3);
 };
 const loadPage=async(page)=>{
  if(busy||closing||disposed||!hasDetails||!link.connected)return;
  busy=true;refresh();
  try{
   const result=await session.page(page);if(disposed||closing)return;
   detailPage=result.page;detailCount=result.count;
   $('[data-page-label]').textContent=`${detailPage+1} / ${detailCount}`;
   $('[data-page-text]').textContent=result.text;
   $('[data-details]').textContent='Refresh details';
   status.textContent='Tag details loaded.';status.classList.remove('error');
  }catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-details]').onclick=()=>loadPage(detailPage);
 $('[data-prev]').onclick=()=>loadPage(detailPage-1);
 $('[data-next]').onclick=()=>loadPage(detailPage+1);
 const poll=async()=>{
  timer=null;if(disposed||closing||busy||!link.connected)return;
  busy=true;refresh();
  try{const result=await session.status();if(disposed)return;if(closing){if(!result.running)terminalDuringClose=result;return;}paint(result);if(result.running)timer=setTimeout(poll,POLL_MS);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 const startProfileAction=async(write)=>{if(disposed||closing||busy||session.used||!canEmulate||!link.connected)return;if(write&&(session.operation!==14||!$('[data-write-confirm]').checked))return;clear();busy=true;canEmulate=false;hasDetails=false;$('[data-write-confirm]').checked=false;refresh();status.textContent=write?'Writing NDEF: keep the tag at the antenna…':'Starting emulation…';status.classList.remove('error');try{await (write?session.writeType4():session.emulate([23,27].includes(session.operation)&&!!$('[data-mutable]').checked));if(!disposed&&!closing)timer=setTimeout(poll,0);}catch(error){if(!disposed&&!closing)fail(error);}finally{busy=false;if(!disposed)refresh();}};
 $('[data-emulate]').onclick=()=>startProfileAction(false);
 $('[data-write]').onclick=()=>startProfileAction(true);
 $('[data-aes-write]').onclick=async()=>{
  if(disposed||closing||busy||session.used||!canEmulate||session.operation!==10||!$('[data-aes-confirm]').checked||!link.connected)return;
  const copyKey=!!$('[data-aes-copy-key]').checked;
  clear();busy=true;canEmulate=false;$('[data-aes-confirm]').checked=false;refresh();status.textContent='Writing AES pages: keep the tag at the antenna…';
  try{await session.writeUlAes(copyKey);if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-slix-write]').onclick=async()=>{
  if(disposed||closing||busy||session.used||!canEmulate||session.operation!==23||!$('[data-slix-confirm]').checked||!link.connected)return;
  clear();busy=true;canEmulate=false;$('[data-slix-confirm]').checked=false;refresh();status.textContent='Restoring and verifying SLIX data…';
  try{await session.writeSlix();if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-st-write]').onclick=async()=>{
  if(disposed||closing||busy||session.used||!session.completed||session.operation!==5||!$('[data-st-confirm]').checked||!link.connected)return;
  const block=$('[data-st-block]').value.trim(),hex=$('[data-st-bytes]').value.trim();
  if(!/^[0-9a-fA-F]{2}$/.test(block)||!/^[0-9a-fA-F]{8}$/.test(hex)){fail(Error('Enter a two-digit block and exactly eight hexadecimal data digits.'));return;}
  const data=Uint8Array.from(hex.match(/../g),byte=>parseInt(byte,16));
  clear();busy=true;$('[data-st-confirm]').checked=false;refresh();status.textContent='Writing and checking ST25TB block…';
  try{await session.writeSt25tb(parseInt(block,16),data);if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-plus-write]').onclick=async()=>{
  if(disposed||closing||busy||session.used||!canEmulate||session.operation!==27||!$('[data-plus-confirm]').checked||!link.connected)return;
  const transport=$('[data-plus-transport]').value;
  if(!['encrypted','plain'].includes(transport)){fail(Error('Choose a Plus write transport.'));return;}
  clear();busy=true;canEmulate=false;$('[data-plus-confirm]').checked=false;refresh();
  status.textContent='Writing Plus blocks: keep the card at the antenna…';
  try{await session.writePlus(transport==='encrypted');if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-save-session]').onclick=async()=>{
  if(disposed||closing||busy||session.used||!link.connected)return;
  clear();busy=true;refresh();status.textContent='Saving session copy…';
  try{await ([42,43].includes(session.operation)?session.saveClassic():session.saveSession());if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-browse]').onclick=async()=>{if(busy||closing||disposed||session.used||!link.connected)return;busy=true;refresh();try{const file=await pickFile(link,{title:classicWrite?'Choose Classic dump':'Choose NFC profile',root:'/sdcard/nfc/dumps',extensions:classicWrite?['.bin']:Number($('[data-type]').value)===6?['.nfc','.bin']:['.nfc']});if(!disposed&&!closing&&file){if(file.path!=='/sdcard/nfc/dumps/'+file.name)throw Error('Choose a profile directly inside /sdcard/nfc/dumps.');if(classicWrite&&file.size!==1024)throw Error('Choose a 1,024-byte raw Classic dump.');selectedFile=file;$('[data-classic-confirm]').checked=false;canEmulate=false;$('[data-filename]').textContent=file.name;}}catch(error){if(!disposed&&!closing)fail(error);}finally{busy=false;if(!disposed)refresh();}};
 $('[data-start]').onclick=async()=>{
  if(disposed||closing||busy||session.used||!link.connected||(fileMode&&!selectedFile))return;
  if(classicWrite&&(!$('[data-classic-confirm]').checked||(Number($('[data-type]').value)===0&&!selectedFile)))return;
  if($('[data-secure]').checked&&!$('[data-key]').value){fail(Error('Enter a key before enabling secure read.'));$('[data-key]').focus();return;}
  clear();$('[data-classic-confirm]').checked=false;$('[data-aes-confirm]').checked=false;$('[data-aes-copy-key]').checked=false;$('[data-slix-confirm]').checked=false;$('[data-st-confirm]').checked=false;$('[data-plus-confirm]').checked=false;$('[data-mutable]').checked=false;session=new NfcProtocolSession(link);hasDetails=false;canEmulate=false;$('[data-write-confirm]').checked=false;detailPage=detailCount=0;
  $('[data-page-text]').textContent='';$('[data-page-label]').textContent='';busy=true;refresh();
  $('[data-lines]').replaceChildren();$('[data-heading]').textContent=(fileMode||cardMode)?'Loading saved profile':'Starting reader';status.textContent='Starting NFC operation…';status.classList.remove('error');
  const credentials=!fileMode&&!cardMode&&!classicWrite&&Number($('[data-type]').value)===6?{slix:slixFields.map(field=>field.value)}:$('[data-key]').value?{key:$('[data-key]').value,secure:$('[data-secure]').checked}:null;clearKey();
  try{const pending=classicWrite?session.writeClassic(Number($('[data-type]').value)===1?$('[data-classic-text]').value:selectedFile.name,Number($('[data-type]').value)===1):cardMode?session.loadSavedCard(savedCard.record):fileMode?session.load(Number($('[data-type]').value),selectedFile.name,fileSelection?.record??null):session.start(Number($('[data-type]').value),credentials);if(credentials){credentials.key='';credentials.slix?.fill('');}if(classicWrite)$('[data-classic-text]').value='';await pending;if(!disposed&&!closing)timer=setTimeout(poll,0);}
  catch(error){if(!disposed&&!closing)fail(error);}
  finally{busy=false;if(!disposed)refresh();}
 };
 $('[data-refresh]').onclick=()=>{clear();void poll();};
 const settle=async(closeAfter)=>{
  if(disposed||closing)return;clearKey();closing=true;clear();refresh();status.textContent='Waiting for NFC cleanup…';
  try{
   const deadline=Date.now()+STOP_WAIT_MS;
   for(;;){
    let result=await session.stop();
    if(disposed)return;
    result=result||terminalDuringClose;terminalDuringClose=null;
    if(!result||!result.running){
     if(result){
      if(!closeAfter&&[42,43].includes(result.operation))session.closing=false;
      paint(result);
      if(closeAfter&&(result.error||result.state===3)){
       status.textContent+=' Review the result above; Close again to leave.';
       return;
      }
     }
     break;
    }
    if(Date.now()>=deadline)throw Error('Reader is still stopping. Retry Stop or Close.');
    await new Promise(resolve=>setTimeout(resolve,STOP_RETRY_MS));
   }
   if(closeAfter&&!disposed){await session.releaseClassic();if(!disposed)dialog.close();}
  }catch(error){if(!disposed)fail(error);}
  finally{closing=false;if(!disposed)refresh();}
 };
 $('[data-stop]').onclick=()=>settle(false);$('[data-close]').onclick=()=>settle(true);
 dialog.addEventListener('cancel',event=>{event.preventDefault();void settle(true);});
 const lost=()=>{$('[data-classic-text]').value='';clearKey();closing=true;session.closing=true;clear();refresh();status.textContent='Disconnected. Finishing pending request…';void session.tail.then(()=>{if(!disposed)dialog.close();});};
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{$('[data-classic-text]').value='';clearKey();disposed=true;session.closing=true;clear();link.removeEventListener('disconnected',lost);dialog.remove();void session.tail.then(finish);},{once:true});
 if(fileSelection){$('[data-type]').value=String(fileSelection.kind);$('[data-filename]').textContent=fileSelection.name;}
 document.body.append(dialog);dialog.showModal();refresh();await done;
}
