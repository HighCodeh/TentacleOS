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

import {RFID_OPERATIONS as OP,RFID_PAGE_SIZE,RFID_PATH_PAGE_SIZE,RFID_SCAN_MAX,RFID_NAME_STYLES,RFID_READ_EVENTS,RfidSession,formatRfidTimer,rfidFileRequest,rfidRawPairFile,rfidPathKey} from './rfid_native.mjs';
const ESP_ERR_NOT_ALLOWED=0x10d;
const RFID_FILE_ERR_REPORT_IN_USE=0x524601;
const ESP_FAIL=-1,ESP_ERR_NO_MEM=0x101,ESP_ERR_INVALID_STATE=0x103,ESP_ERR_INVALID_SIZE=0x104,ESP_ERR_NOT_FOUND=0x105;
const ESP_ERR_NOT_SUPPORTED=0x106,ESP_ERR_TIMEOUT=0x107,ESP_ERR_INVALID_RESPONSE=0x108;
const DELETE_PREVIEW_BYTES=7;
const rawAnalysis=operation=>operation===OP.rawAnalyze||operation===OP.rawPair;
export async function showRfidNative(link,file=null){
 const initial=file===null?null:rfidFileRequest(file.directory,file.name);
 if(file!==null&&!initial)throw Error('Select a file inside the RFID library or archive.');
 const fileRoot=archive=>archive?'/sdcard/lfrfid/':'/sdcard/rfid/';
 const dialog=document.createElement('dialog');dialog.className='editor-dialog transfer-dialog rfid-workbench';
 dialog.setAttribute?.('aria-labelledby','rfid-title');
 dialog.innerHTML=`<h2 id="rfid-title">LF RFID <span class="muted">125 kHz</span></h2>
 <div class="rfid-controls form" data-editor>
 <label>Protocol<select data-protocol><option value="255">Automatic (read)</option><option value="253">Read ASK only</option><option value="254">Read PSK only</option></select></label>
 <label>Record data (hex)<textarea data-hex maxlength="64" rows="2" spellcheck="false"></textarea></label>
 <p class="muted" data-size>Loading native protocol catalog…</p>
 <p class="muted" data-reading hidden></p>
 <div class="toolbar"><button class="primary" data-read>Read tag</button><button data-retry hidden>Retry last read</button><button data-info>Record details</button><button data-layout>Memory plan</button><button data-emulate>Emulate</button></div>
 <div class="rfid-tools">
 <details><summary>Write to a blank tag</summary><div class="form">
 <label>Write target<select data-target><option value="0">T5577</option><option value="1">EM4305</option></select></label>
 <label class="check"><input type="checkbox" data-confirm>Confirm writing this record to my blank tag</label><button data-write>Write and verify</button>
 </div></details>
 <details data-library><summary>microSD library</summary><div class="form">
 <p class="muted" data-folder>/sdcard/rfid</p>
 <div class="toolbar"><button data-parent>Parent folder</button><button data-root>Library root</button></div>
 <button data-prepare>Check or create /sdcard/rfid</button>
 <label>Name style<select data-name-style></select></label>
 <label>microSD filename<input data-name maxlength="63" placeholder="My_tag.rfid"></label>
 <div class="toolbar"><button data-suggest>Suggest name</button><button data-save>Save record</button><button data-load>Load file</button></div>
 <label>Find exact filename or folder<input data-entry maxlength="63" placeholder="Blank uses the filename above" spellcheck="false"></label>
 <div class="toolbar"><button data-list>Browse microSD</button><button data-locate>Find in library</button></div>
 <label>When selecting a file<select data-file-action><option value="load">Open record</option><option value="fileInfo">Show file information</option><option value="move">Move to folder</option><option value="pin">Add to favorites</option><option value="rename">Rename file</option><option value="delete">Delete file</option></select></label>
 <div class="actions" data-files></div><div class="toolbar"><button data-prev>Previous page</button><button data-next>Next page</button></div>
 <label>New filename<input data-destination maxlength="63" placeholder="New_name.rfid"></label>
 <button data-rename>Rename file</button>
 <p class="muted" data-file-target hidden></p>
 <label class="check"><input type="checkbox" data-edit-confirm>Confirm replacing this file with the edited data</label>
 <button data-edit>Save changes</button>
 <label class="check"><input type="checkbox" data-delete-confirm>Confirm deleting the selected file</label>
 <p class="muted" data-delete-preview hidden></p><button data-delete>Delete file</button>
 </div></details>
 <details><summary>Search RFID files</summary><div class="form">
 <label>Part of a filename<input data-query maxlength="63" placeholder="Name, .rfid or .raw" spellcheck="false"></label>
 <div class="toolbar"><button data-search>Search library</button><button data-archive>Browse archive</button></div>
 <p class="muted">Leave the name blank to browse all files in /sdcard/lfrfid. The archive is read-only here.</p>
 <label data-archive-options hidden>When selecting an archive file<select data-archive-action><option value="fileInfo">Show file information</option><option value="rawAnalyze">Analyze RAW file</option></select></label>
 <label data-library-options>When selecting a result<select data-match-action><option value="fileInfo">Show file information</option><option value="open">Show in folder</option><option value="rawAnalyze">Analyze RAW file</option><option value="move">Move to folder</option><option value="pin">Add to favorites</option><option value="rename">Rename file</option><option value="delete">Delete file</option></select></label>
 <p class="muted" data-match-label hidden></p>
 <div class="actions" data-matches></div>
 <div class="toolbar"><button data-search-prev>Previous page</button><button data-search-next>Next page</button></div>
 </div></details>
 <details data-favorite-panel><summary>Favorites</summary><div class="form">
 <p class="muted">Choose Add to favorites from the library, RAW files or search. Removing a favorite keeps its file.</p>
 <button data-favorites>Show favorites</button>
 <label>When selecting a favorite<select data-favorite-action><option value="fileInfo">Show file information</option><option value="open">Show in folder</option><option value="rawAnalyze">Analyze RAW file</option><option value="move">Move to folder</option><option value="up">Move up</option><option value="down">Move down</option><option value="unpin">Remove from favorites</option><option value="rename">Rename file</option><option value="delete">Delete file</option></select></label>
 <p data-favorite-label hidden></p>
 <div class="actions" data-favorite-files></div>
 <div class="toolbar"><button data-favorite-prev>Previous page</button><button data-favorite-next>Next page</button></div>
 </div></details>
 <details data-organize><summary>Organize files</summary><div class="form">
 <div class="form" data-review-panel hidden>
 <strong data-review-title></strong>
 <pre data-review-path></pre>
 <label data-review-rename>New filename including extension<input data-review-next maxlength="63" spellcheck="false"></label>
 <label class="check"><input type="checkbox" data-review-confirm><span data-review-label></span></label>
 <div class="toolbar"><button data-review-cancel>Cancel</button><button data-review-apply></button></div>
 </div>
 <p class="muted">Use paths relative to /sdcard/rfid. Parent folders must already exist.</p>
 <label>New folder path<input data-new-folder maxlength="63" placeholder="Lab/Archive" spellcheck="false"></label>
 <button data-mkdir>Create folder</button>
 <label>File to move<input data-move-source maxlength="127" placeholder="Lab/Example.rfid" spellcheck="false"></label>
 <label>Destination folder (/ for root)<input data-move-folder maxlength="63" placeholder="Lab/Archive" spellcheck="false"></label>
 <label class="check"><input type="checkbox" data-move-confirm>Confirm moving this file without replacing any file</label>
 <button data-move>Move file</button>
 </div></details>
 <details><summary>Tag diagnostics</summary><div class="form">
 <p class="muted">Read public settings or authenticated EM4305 memory words. Passwords are sent only for the requested transaction.</p>
 <button data-config>Read EM4305 configuration</button>
 <label>EM4305 word (0–15)<input data-em4305-word type="number" min="0" max="15" step="1" value="4"></label>
 <label>EM4305 password (8 hex digits)<input data-em4305-password maxlength="8" inputmode="text" spellcheck="false" placeholder="00000000"></label>
 <label>Write data (8 hex digits)<input data-em4305-data maxlength="8" inputmode="text" spellcheck="false" placeholder="00000000"></label>
 <label class="check"><input type="checkbox" data-em4305-confirm>Confirm authenticated EM4305 write</label>
 <div class="toolbar"><button data-em4305-read>Read authenticated word</button><button data-em4305-write>Write authenticated word</button></div>
 </div></details>
 <details><summary>RAW capture and replay</summary><div class="form">
 <p class="muted">Capture stores a Flipper-compatible archive RAW file. Replay keeps the LF field active until Stop.</p>
 <label>RAW filename<input data-raw-capture-name maxlength="63" placeholder="Capture.ask.raw"></label>
 <label>Capture mode<select data-raw-capture-mode><option value="253">ASK</option><option value="254">PSK</option></select></label>
 <div class="toolbar"><button data-raw-capture>Capture RAW</button><button data-raw-replay>Replay RAW</button></div>
 </div></details>
 <details><summary>Field and carrier</summary><div class="form">
 <button data-detect>Detect external field · 5 s</button>
 <p class="muted">Detection is passive. Starting a tune drives the antenna for up to 15 seconds.</p>
 <label>Frequency (Hz)<input data-hz type="number" min="62500" max="140000" step="1" value="125000"></label>
 <label>Duty (per thousand)<input data-duty type="number" min="100" max="900" step="1" value="500"></label>
 <div class="toolbar"><button data-tune>Start carrier tune</button><button data-adjust>Apply adjustment</button></div>
 <p data-adjust-status role="status"></p>
 <details><summary>Timer preview</summary><div class="form">
 <p class="muted">Convert the target to timer settings or fill the target from ticks. A preview never changes the output.</p>
 <button data-preview-drive>Get ticks from target</button>
 <label>Divider (Q8)<input data-divider type="number" min="571" max="1280" step="1" value="640"></label>
 <label>High ticks out of 256<input data-high type="number" min="26" max="230" step="1" value="128"></label>
 <button data-preview-ticks>Fill target from ticks</button>
 <p data-timer-result role="status"></p>
 </div></details>
 </div></details>
 <details data-raw-panel><summary>Signal analysis</summary><div class="form">
 <label>Save statistics on microSD (optional)<input data-report-name maxlength="63" placeholder="Signal.txt"></label>
 <div class="toolbar"><button data-ask>Analyze ASK</button><button data-psk>Analyze PSK</button></div>
 <p class="muted">Read-only statistics from .raw files on microSD. The antenna stays off.</p>
 <p data-raw-folder>/sdcard/rfid</p>
 <label>Exact RAW file or folder<input data-raw-entry maxlength="63" spellcheck="false"></label>
 <div class="toolbar"><button data-raw-list>Browse RAW files</button><button data-raw-locate>Find in library</button><button data-raw-parent>Parent folder</button></div>
 <label>When selecting a RAW file<select data-raw-action><option value="rawAnalyze">Analyze file</option><option value="fileInfo">Show file information</option><option value="move">Move to folder</option><option value="pin">Add to favorites</option><option value="rename">Rename file</option><option value="delete">Delete file</option></select></label>
 <div class="actions" data-raw-files></div>
 <div class="toolbar"><button data-raw-prev>Previous page</button><button data-raw-next>Next page</button></div>
 </div></details>
 </div></div>
 <div class="rfid-footer">
 <div data-feedback id="rfid-feedback" tabindex="0" role="region" aria-label="RFID status and report">
  <p role="status" data-status>Ready. The antenna stays off until you start a radio operation.</p>
  <progress data-raw-progress hidden aria-label="RAW file analysis"></progress>
  <button data-inspect-failure hidden>File information</button>
  <button data-raw-pair hidden>Analyze ASK + PSK</button>
  <pre data-detail></pre>
 </div>
 <div data-discard-panel hidden>
  <p data-discard-message role="alert"></p><div class="toolbar">
  <button data-keep>Keep result</button><button data-discard>Discard</button></div>
 </div>
 <div class="dialog-actions" data-actions>
  <button data-full-report aria-controls="rfid-feedback" aria-expanded="false" hidden>Full report</button>
  <button data-stop>Stop</button><button data-close>Close</button>
 </div>
 </div>`;
 const $=s=>dialog.querySelector(s),session=new RfidSession(link,{isoSummary:true,tuneProgress:true,rawProgress:true,fileDiagnostics:true});
 let busy=false,closing=false,disposed=false,timer,finish,inflight=Promise.resolve(),page=[],more=false,cursors=[''],submitted,folder='';
 for(const [id,label] of RFID_NAME_STYLES.entries()){
  const option=document.createElement('option');option.value=String(id);option.textContent=label;
  $('[data-name-style]').append(option);
 }
 $('[data-name-style]').value='0';
 const parents=[];
 let raw={folder:'',cursors:[''],files:[],more:false};
 const rawParents=[];
 let search={archive:false,query:'',cursors:[],paths:[],more:false};
 let favorites={page:0,paths:[],more:false,total:0};
 let review=null;
 let hasReport=false,reportOpen=false,editorScroll=0;
 let unsavedRead=null,draftProtocol=null,decision=null,knownFile=null,inspectPath=null,pairPath=null;
 let previewing=false,previewRevision=0;
 const hasUnsaved=()=>!!unsavedRead||draftProtocol!==null;
 const done=new Promise(resolve=>finish=resolve);
 const activityText=a=>a?.lastMode?' · Last mode '+(a.lastMode===2?'PSK':'ASK')+
  ' · Phases ASK '+a.askStarts+' / PSK '+a.pskStarts+
  ' · Signals '+a.signalStarts+' · Candidates '+a.candidateStarts:'';
 const settingText=drive=>drive.hz+' Hz · '+(drive.duty/10).toFixed(1)+'%';
 const showProtocol=(brief='')=>{
  const id=$('[data-protocol]').value,info=session.catalog[Number(id)];
  $('[data-size]').textContent=info?(info.label??info.name)+' · '+info.size+' data bytes'+(brief?'\n'+brief:''):
   ({'253':'Read ASK only','254':'Read PSK only'}[id]??'Automatic ASK / PSK detection');
 };
 const showReading=()=>{
  const summary=$('[data-reading]');
  summary.hidden=!unsavedRead;
  summary.textContent=unsavedRead?(unsavedRead.edited?'Edited record':'Unsaved reading')+
   (unsavedRead.current?'':unsavedRead.summary):'';
 };
 const showTarget=()=>{
  const target=$('[data-file-target]'),name=$('[data-name]').value;
  const prior=knownFile?.folder===folder&&knownFile.name===name?knownFile.label:'';
  target.hidden=!name;
  target.textContent=name?'Edit or delete · /sdcard/rfid/'+(folder?folder+'/':'')+name+
   (prior?' · Last confirmed protocol '+prior:''):'';
 };
 const controls=()=>{
  showReading();showTarget();
  const locked=!!decision||busy||previewing||closing||session.attempted||session.pending||session.stopping||(!initial&&!session.catalog.length)||!link.connected;
  const blocked=locked||reportOpen||!!initial;
  const expand=$('[data-full-report]');
  expand.hidden=!!initial||!hasReport;
  expand.disabled=locked||expand.hidden;
  $('[data-stop]').hidden=hasReport||!!initial&&!session.attempted&&!session.pending;
  $('[data-close]').hidden=reportOpen;
  for(const selector of ['protocol','hex','target','confirm','name','read','emulate','write','name-style','suggest','save','load','list','entry','locate','prepare','delete-confirm','delete','edit','edit-confirm','rename','destination','info','layout','config','detect','tune','ask','psk','report-name'])$(`[data-${selector}]`).disabled=blocked;
  for(const name of ['new-folder','mkdir','move-source','move-folder','move-confirm','move'])
   $('[data-'+name+']').disabled=blocked;
  for(const name of ['em4305-word','em4305-password','em4305-data','em4305-confirm','em4305-read','em4305-write','raw-capture-name','raw-capture-mode','raw-capture','raw-replay'])
   $('[data-'+name+']').disabled=blocked;
  for(const name of ['review-next','review-confirm','review-cancel','review-apply'])
   $('[data-'+name+']').disabled=blocked||!review;
  const tuning=session.attempted&&session.operation===OP.tune&&!closing&&!session.stopping&&link.connected;
  const lockTarget=previewing||!!session.adjusting||(blocked&&!tuning);
  for(const name of ['hz','duty','divider','high','preview-drive','preview-ticks'])
   $('[data-'+name+']').disabled=lockTarget;
  $('[data-adjust]').disabled=lockTarget||!tuning||!session.canAdjust;
  $('[data-stop]').disabled=closing||session.stopping||(!session.attempted&&!session.pending)||!link.connected;
  $('[data-close]').disabled=closing||!!decision;
  $('[data-retry]').hidden=!unsavedRead;
  $('[data-retry]').disabled=blocked||!unsavedRead;
  $('[data-inspect-failure]').hidden=!inspectPath;
  $('[data-inspect-failure]').disabled=locked||!inspectPath;
  $('[data-raw-pair]').hidden=!hasReport||!pairPath;
  $('[data-raw-pair]').disabled=locked||!hasReport||!pairPath;
  $('[data-discard-panel]').hidden=!decision;
  $('[data-actions]').hidden=$('[data-feedback]').hidden=!!decision;
  $('[data-discard]').disabled=$('[data-keep]').disabled=!decision||closing||disposed;
  $('[data-root]').disabled=$('[data-parent]').disabled=blocked||!folder;
  $('[data-next]').disabled=blocked||!more;$('[data-prev]').disabled=blocked||cursors.length<2;
  for(const button of $('[data-files]').children)button.disabled=blocked;
  $('[data-file-action]').disabled=$('[data-raw-action]').disabled=blocked;
  $('[data-raw-entry]').disabled=$('[data-raw-locate]').disabled=$('[data-raw-list]').disabled=blocked;
  $('[data-raw-parent]').disabled=blocked||!raw.folder;
  $('[data-raw-prev]').disabled=blocked||raw.cursors.length<2;
  $('[data-raw-next]').disabled=blocked||!raw.more;
  for(const button of $('[data-raw-files]').children)button.disabled=blocked;
  $('[data-query]').disabled=$('[data-search]').disabled=$('[data-archive]').disabled=blocked;
  $('[data-library-options]').hidden=search.archive;
  $('[data-archive-options]').hidden=!search.archive;
  $('[data-match-action]').disabled=blocked||search.archive;
  $('[data-archive-action]').disabled=blocked||!search.archive;
  const matchAction=$(search.archive?'[data-archive-action]':'[data-match-action]').value;
  $('[data-search-prev]').disabled=blocked||search.cursors.length<2;
  $('[data-search-next]').disabled=blocked||!search.more;
  const rawOnly=(action,path)=>action==='rawAnalyze'&&!path?.name.toLowerCase().endsWith('.raw');
  for(const [i,button] of Array.from($('[data-matches]').children).entries())
   button.disabled=blocked||rawOnly(matchAction,search.paths[i]);
  $('[data-favorites]').disabled=$('[data-favorite-action]').disabled=blocked;
  $('[data-favorite-prev]').disabled=blocked||!favorites.page;
  $('[data-favorite-next]').disabled=blocked||!favorites.more;
  const favoriteAction=$('[data-favorite-action]').value;
  for(const [i,button] of Array.from($('[data-favorite-files]').children).entries()){
   const index=favorites.page*RFID_PATH_PAGE_SIZE+i;
   button.disabled=blocked||rawOnly(favoriteAction,favorites.paths[i])||(favoriteAction==='up'&&!index)||(favoriteAction==='down'&&index+1===favorites.total);
  }
 };
 const toggleReport=()=>{
  const expand=$('[data-full-report]'),editor=$('[data-editor]'),feedback=$('[data-feedback]');
  if(disposed||closing||!link.connected||!hasReport||expand.disabled)return;
  if(!reportOpen)editorScroll=editor.scrollTop;
  reportOpen=!reportOpen;
  editor.hidden=reportOpen;
  dialog.setAttribute('data-report-open',String(reportOpen));
  expand.setAttribute('aria-expanded',String(reportOpen));
  expand.textContent=reportOpen?'Back to editor':'Full report';
  controls();
  if(reportOpen){
   feedback.scrollTop=0;
   feedback.focus?.({preventScroll:true});
  }else{
   editor.scrollTop=editorScroll;
   expand.focus?.({preventScroll:true});
  }
 };
 $('[data-full-report]').onclick=toggleReport;
 const confirmDiscard=(label,work)=>{
  if(decision||busy||closing||disposed||!link.connected||session.attempted||session.pending||session.stopping)return;
  if(!hasUnsaved()){work();return;}
  resetConfirmation();
  decision=work;
  const subject=draftProtocol===null?'the unsaved reading':'the entered data';
  $('[data-discard-message]').textContent='Discard '+subject+' and '+label+'?';
  $('[data-discard]').textContent='Discard and '+label;
  controls();
  $('[data-keep]').focus?.();
 };
 const decide=discard=>{
  if(!decision||closing||disposed||!link.connected)return;
  const work=decision;
  decision=null;
  controls();
  if(discard)work();
  else $(unsavedRead?'[data-retry]':'[data-hex]').focus?.();
 };
 $('[data-keep]').onclick=()=>decide(false);
 $('[data-discard]').onclick=()=>decide(true);
 const errorText=state=>{
  let text=state.label;
  if([OP.read,OP.signal,OP.config,OP.emulate,OP.write,OP.rawCapture,OP.rawEmulate,OP.em4305Read,OP.em4305Write].includes(state.operation))text+=' · '+state.pulses+' pulses';
  if(state.operation===OP.read&&state.stage===2){
   const f=state.readFlags;
   text+=!f?' · Settling':' · '+(f&2?'PSK':'ASK')+(f&16?(f&2?' 2/2':' 1/2'):'')+
         (f&8?' · Confirming':f&4?' · Signal detected':' · Listening');
  }
  text+=activityText(state.activity);
  if(state.operation===OP.tune&&!state.active&&state.adjustmentWindow>state.field.windows)
   text+=' · Last adjustment not sampled.';
  if(state.operation===OP.config&&state.stage===9)text+=' · No verified public configuration. Protection state unknown.';
  if([OP.detect,OP.tune,OP.signal,OP.config].includes(state.operation)&&state.stage===9&&state.error===ESP_ERR_NOT_ALLOWED){
   text+=' · LF output high. Check GPIO2 and GPIO11 before retrying.';
  }
  if(state.operation===OP.signal&&submitted?.name&&state.stage===9){
   if(state.error===RFID_FILE_ERR_REPORT_IN_USE)text+=' · Report name already in use. Choose a new .txt filename.';
   else if(state.error===ESP_ERR_INVALID_STATE||state.error===ESP_FAIL)text+=' · Check the LF frontend and microSD report destination.';
  }
  if(state.operation===OP.write&&state.stage===9){
   if(state.error===ESP_ERR_TIMEOUT)text+=' · Write timed out.';
   else if(!state.submitted&&state.error===ESP_ERR_NOT_SUPPORTED)text+=' · Write unsupported for this target.';
   else if(state.record&&state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Readback mismatch.';
  }
  if([OP.rawCapture,OP.rawEmulate].includes(state.operation)){
   if(state.stage===1)text+=' · '+(state.operation===OP.rawCapture?'Capturing RAW.':'Replaying RAW file.');
   if(state.stage===7)text+=' · '+(state.operation===OP.rawCapture?'RAW file saved.':'RAW replay finished.');
   if(state.stage===9)text+=' · Check the RAW filename, field and microSD card.';
  }
  if([OP.em4305Read,OP.em4305Write].includes(state.operation)){
   if(state.stage===1)text+=' · Authenticating EM4305.';
   if(state.stage===2)text+=' · Reading authenticated memory.';
   if(state.stage===7)text+=' · '+(state.operation===OP.em4305Read?'Authenticated word read.':'Write and readback verified.');
   if(state.stage===9)text+=' · Authentication, memory access or readback failed.';
  }
  if([OP.save,OP.rename].includes(state.operation)&&state.stage===9){
   if(state.error===ESP_ERR_NOT_ALLOWED)text+=' · Name already in use. Choose another filename.';
   else if(state.error===ESP_ERR_INVALID_STATE||state.error===ESP_FAIL)text+=' · Check the microSD card, folder and filename.';
  }
  if([OP.rename,OP.delete].includes(state.operation)&&state.stage===9){
   if(state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Check the favorites index.';
   else if(state.error===ESP_ERR_NOT_FOUND)text+=' · RFID source file not found.';
  }
  if([OP.load,OP.edit].includes(state.operation)&&state.stage===9){
   if(state.fileProblem){
    const {reason,line}=state.fileProblem;
    text+=' · '+reason+(line?' · Line '+line:'');
   }else if(state.error===ESP_ERR_NOT_SUPPORTED)text+=' · Unsupported RFID file version or protocol.';
   else if(state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Invalid RFID file. Check its header and data.';
   else if(state.error===ESP_ERR_INVALID_SIZE)text+=' · Invalid RFID file size. Expected 1 to 512 bytes.';
   else if(state.error===ESP_ERR_NOT_FOUND)text+=' · RFID file not found. Check the folder and filename.';
  }
  if(state.operation===OP.favorites){
   if(state.stage===1)text+=' · Checking favorites.';
   if(state.stage===7){
    const feedback={list:'Favorites loaded.',pin:'In favorites.',unpin:'Favorite removed.',up:'Moved up.',down:'Moved down.'};
    text+=' · '+feedback[state.favorite.action];
   }
   if(state.stage===9){
    if(state.error===ESP_ERR_NOT_FOUND)text+=' · File, favorite or page not found.';
    else if(state.error===ESP_ERR_NOT_ALLOWED)text+=' · Favorite already at the edge.';
    else if(state.error===ESP_ERR_INVALID_SIZE)text+=' · Favorites full (32) or file beyond the folder scan limit (4096).';
    else if(state.error===ESP_ERR_NO_MEM)text+=' · Not enough memory for favorites.';
    else text+=' · Check the favorites index and microSD card.';
   }
  }
  if([OP.createFolder,OP.move].includes(state.operation)){
   const moving=state.operation===OP.move;
   if(state.stage===1)text+=moving?' · Moving file.':' · Creating folder.';
   if(state.stage===7)text+=moving?' · File moved.':' · Folder created.';
   if(state.stage===9){
    if(state.error===ESP_ERR_NOT_ALLOWED)text+=' · Destination already exists.';
    else if(state.error===ESP_ERR_NOT_FOUND)text+=' · Missing source or parent folder.';
    else if(moving&&state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Check the favorites index.';
    else text+=' · Check the library and microSD card before retrying.';
   }
  }
  if([OP.rawRename,OP.rawDelete].includes(state.operation)){
   const rename=state.operation===OP.rawRename;
   if(state.stage===1)text+=rename?' · Renaming RAW file.':' · Deleting RAW file.';
   if(state.stage===7)text+=rename?' · RAW file renamed.':' · RAW file deleted.';
   if(state.stage===9){
    if(state.error===ESP_ERR_NOT_ALLOWED)text+=' · Destination already exists.';
    else if(state.error===ESP_ERR_NOT_FOUND)text+=' · RAW source file not found.';
    else if(state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Check the favorites index.';
    else text+=' · Check the RAW file and microSD card before retrying.';
   }
  }
  if(state.operation===OP.prepare){
   if(state.stage===1)text+=' · Checking /sdcard/rfid.';
   if(state.stage===7)text+=' · Library ready at /sdcard/rfid.';
   if(state.stage===9)text+=' · Check /sdcard/rfid and the microSD card.';
  }
  if(state.operation===OP.locate||state.operation===OP.rawLocate){
   if(state.stage===1)text+=' · Finding entry.';
   if(state.location){
    const position=state.location.position;
    text+=' · Page '+(Math.floor(position/RFID_PAGE_SIZE)+1)+' · Row '+(position%RFID_PAGE_SIZE+1);
   }
  }
  if(state.operation===OP.search){
   if(state.stage===1)text+=submitted.archive?' · Searching /sdcard/lfrfid.':' · Searching RFID folders.';
   if(state.stage===7){
    const count=state.paths.length;
    text+=count?' · '+count+(count===1?' match':' matches')+' on this page.':' · No matching files.';
   }
   if(state.stage===9){
    if(submitted.archive&&state.error===ESP_ERR_NOT_FOUND)text+=' · Archive not found at /sdcard/lfrfid.';
    else if(state.error===ESP_ERR_INVALID_SIZE)text+=' · More than '+RFID_SCAN_MAX+' entries in the '+(submitted.archive?'archive.':'library.');
    else if(state.error===ESP_ERR_NO_MEM)text+=' · Not enough memory to search.';
    else text+=' · Search failed. Check the microSD card.';
   }
  }
  if(state.operation===OP.fileInfo){
   if(state.stage===1)text+=' · Checking file information.';
   if(state.stage===9){
    if(state.error===ESP_ERR_NOT_FOUND)text+=' · File not found. Check the folder and filename.';
    else if(state.error===ESP_ERR_NO_MEM)text+=' · Not enough memory to inspect file.';
    else text+=' · Cannot inspect file. Check the filename and microSD card.';
   }
  }
  if(rawAnalysis(state.operation)){
   const progress=state.rawProgress;
   const part=progress?.part===1?'ASK (1/2)':progress?.part===2?'PSK (2/2)':'';
   if(state.stage===1){
    const label=part||(state.operation===OP.rawPair?'RAW pair':'RAW file');
    text=progress?.size?'Analyzing '+label+' · '+Math.floor(100*progress.offset/progress.size)+
     '% · '+progress.offset+' / '+progress.size+' bytes':text+' · Analyzing '+label+'.';
   }
   if(state.stage===9){
    if(part)text+=' · '+part;
    if(progress?.issue)text+=' · '+progress.reason+' · Offset '+progress.offset+' bytes';
    else if(state.error===ESP_ERR_NOT_SUPPORTED)text+=' · Unsupported RAW file version.';
    else if(state.error===ESP_ERR_NOT_FOUND)text+=state.operation===OP.rawPair?
     ' · Both .ask.raw and .psk.raw must be in the same folder.':' · RAW file not found. Check the folder and filename.';
    else if(state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Malformed RAW file.';
    else if(state.error===ESP_ERR_INVALID_SIZE)text+=' · RAW file empty or over 4 MiB.';
    else if(state.error===ESP_ERR_NO_MEM)text+=' · Not enough memory for RAW statistics.';
    else text+=' · Check the RAW filename, folder and microSD card.';
   }
  }
  if([OP.list,OP.locate,OP.rawList,OP.rawLocate].includes(state.operation)&&state.stage===9){
   if(state.error===ESP_ERR_INVALID_RESPONSE)text+=' · Invalid RFID file list.';
   else if(state.error===ESP_ERR_NO_MEM)text+=' · Not enough memory to list files.';
   else if(state.error===ESP_ERR_NOT_FOUND&&[OP.locate,OP.rawLocate].includes(state.operation))
    text+=' · Entry not found. Check the folder and exact name.';
   else if(state.error===ESP_ERR_NOT_FOUND)text+=' · Folder not found. Check the parent folder.';
   else if(state.error===ESP_ERR_INVALID_SIZE)text+=' · Over '+RFID_SCAN_MAX+' entries in /sdcard/rfid.';
   else if(state.error===ESP_ERR_INVALID_STATE||state.error===ESP_FAIL)text+=' · Check /sdcard/rfid and the microSD card.';
  }
  if(state.stage===9&&state.error===ESP_ERR_INVALID_RESPONSE&&
     [OP.info,OP.signal,OP.layout,OP.detect,OP.tune].includes(state.operation))text+=' · No valid RFID report.';
  if(state.error)text+=' · error 0x'+(state.error>>>0).toString(16);
  if(state.cleanupError)text+=' · cleanup 0x'+(state.cleanupError>>>0).toString(16)+'. Stop retries release.';
  return text;
 };
 const clearLibrary=()=>{
  $('[data-files]').replaceChildren();$('[data-entry]').value='';page=[];more=false;cursors=[''];
 };
 const clearSearch=()=>{
  search={archive:false,query:'',cursors:[],paths:[],more:false};
  $('[data-matches]').replaceChildren();
  $('[data-match-label]').textContent='';$('[data-match-label]').hidden=true;
 };
 const clearFavorites=()=>{
  favorites={page:0,paths:[],more:false,total:0};
  $('[data-favorite-files]').replaceChildren();
  $('[data-favorite-label]').textContent='';$('[data-favorite-label]').hidden=true;
  $('[data-favorite-action]').value='fileInfo';
 };
 const clearFolders=()=>{
  clearLibrary();clearSearch();clearFavorites();parents.length=0;
  rawParents.length=0;raw={folder:'',cursors:[''],files:[],more:false};
  $('[data-raw-files]').replaceChildren();$('[data-raw-folder]').textContent='/sdcard/rfid';
  $('[data-raw-entry]').value='';
 };
 const clearReview=()=>{
  review=null;
  $('[data-review-panel]').hidden=true;
  $('[data-review-path]').textContent='';
  $('[data-review-next]').value='';
  $('[data-review-confirm]').checked=false;
 };
 const reviewFile=(action,{folder,name})=>{
  if(disposed||$('[data-move-source]').disabled)return;
  const rename=action==='rename',raw=name.toLowerCase().endsWith('.raw');
  resetConfirmation();
  inspectPath=pairPath=null;
  hasReport=false;
  $('[data-status]').textContent=rename?'Review the source and new filename.':'Review the file before deleting it.';
  $('[data-detail]').textContent='';
  review={operation:raw?(rename?'rawRename':'rawDelete'):action,folder:folder||undefined,name,fromPath:true};
  $('[data-organize]').open=true;
  $('[data-review-panel]').hidden=false;
  $('[data-review-title]').textContent=rename?'Review rename':'Review deletion';
  $('[data-review-path]').textContent='/sdcard/rfid/'+(folder?folder+'/':'')+name;
  $('[data-review-rename]').hidden=!rename;
  $('[data-review-next]').value=rename?name:'';
  $('[data-review-apply]').textContent=rename?'Rename file':'Delete file';
  $('[data-review-label]').textContent=rename?'Confirm this new filename':'Permanently delete this file and its favorite';
  controls();
  $(rename?'[data-review-next]':'[data-review-cancel]').focus?.();
  $('[data-review-panel]').scrollIntoView?.({block:'nearest'});
 };
 const chooseMove=({folder,name})=>{
  if(disposed||$('[data-move-source]').disabled)return;
  clearReview();
  resetConfirmation();
  $('[data-organize]').open=true;
  $('[data-move-source]').value=(folder?folder+'/':'')+name;
  $('[data-move-folder]').value='';
  $('[data-move-folder]').focus?.();
 };
 const showUnverified=reason=>{
  $('[data-feedback]').scrollTop=0;
  $('[data-status]').textContent='Tag unverified. Its contents may have changed.'+
    (session.attempted?' Use Stop before continuing.':'');
  $('[data-detail]').textContent=reason.replace(/^Tag unverified\. /,'');
 };
 const measuring=()=>session.operation===OP.tune||session.operation===OP.detect;
 const clearLiveMeasurement=()=>{
  $('[data-feedback]').scrollTop=0;
  $('[data-detail]').textContent='';
  $('[data-adjust-status]').textContent='';
  if(submitted)submitted.adjustment=null;
 };
 const unconfirmed=message=>{
  $('[data-raw-progress]').hidden=true;
  resetConfirmation();
  if(measuring())clearLiveMeasurement();
  if(session.operation===OP.write){showUnverified(message+' Result unknown.');return;}
  $('[data-status]').textContent=message+' Result unknown.'+(session.attempted?' Use Stop before continuing.':'');
  if(session.operation===OP.read)$('[data-detail]').textContent='';
  if(submitted?.fromPath){
   clearFolders();knownFile=null;
   $('[data-detail]').textContent='File change unconfirmed. Check the folder and favorites before trying again.';
  }else if([OP.save,OP.delete,OP.rename,OP.edit].includes(session.operation)){
   knownFile=null;
   clearLibrary();clearSearch();clearFavorites();
   $('[data-detail]').textContent='Browse microSD and check the file before trying again.';
  }else if([OP.createFolder,OP.move].includes(session.operation)){
   clearFolders();knownFile=null;
   $('[data-detail]').textContent='Folder change unconfirmed. Browse microSD before trying again.';
  }else if(session.operation===OP.favorites&&submitted.favorite.action!=='list'){
   clearFavorites();
   $('[data-detail]').textContent='Change unconfirmed. Check favorites before trying again.';
  }else if(session.operation===OP.prepare){
   $('[data-detail]').textContent='Check /sdcard/rfid on the microSD card.';
  }else if(session.operation===OP.signal&&submitted.name){
   $('[data-detail]').textContent='Check the report on microSD before trying again.';
  }
 };
 const locationCursors=(location,next)=>{
  if(!location)return next;
  const index=Math.floor(location.position/RFID_PAGE_SIZE);
  const history=Array(index+1).fill(null);
  history[0]='';
  if(index)history[index]=location.cursor;
  return history;
 };
 const markLocated=button=>{
  button.className='primary';
  button.setAttribute?.('aria-current','true');
  button.focus?.();
 };
 const paint=state=>{
  if(state.submitted&&!state.active&&state.stage!==7){
   showUnverified(errorText(state));
   return;
  }
  $('[data-status]').textContent=errorText(state);
  const meter=$('[data-raw-progress]');
  meter.hidden=state.stage!==1||!state.rawProgress?.size;
  if(!meter.hidden){
   meter.max=state.rawProgress.size;
   meter.value=state.rawProgress.offset;
  }
  if(state.history){
   const {events,count}=state.history,first=count-events.length+1;
   const detail=events.map((id,i)=>(first+i)+'. '+RFID_READ_EVENTS[id]);
   $('[data-detail]').textContent=events.length?'Read events '+first+'–'+count+'\n'+detail.join('\n'):'';
  }
  if(state.field){
   const f=state.field;
   if(state.stage===2){
    const timer=f.timerHz?'LEDC timer '+f.timerHz+' Hz · '+(f.timerDuty/10).toFixed(1)+'%\n':'';
    const value=state.operation===OP.tune?'Set '+settingText(f)+'\n'+timer:'Passive detection\n';
    $('[data-detail]').textContent=f.windows?value+'Field '+(f.present?'present':'absent')+' · '+f.measured+' Hz\n'+f.edges+' data edges · sample '+f.windows:'Waiting for first sample…';
    const requested=submitted.adjustment,first=state.adjustmentWindow;
    if(requested&&f.windows>requested.after&&requested.hz===f.hz&&requested.duty===f.duty&&
       (first===undefined||f.windows>=first)){
     $('[data-adjust-status]').textContent=first===undefined?
      'Sample matches '+settingText(f)+'. Older firmware cannot verify adjustment timing.':
      'Applied setting confirmed · '+settingText(f)+'.';
     submitted.adjustment=null;
    }
   }else{
    $('[data-feedback]').scrollTop=0;
    $('[data-detail]').textContent='';
    $('[data-adjust-status]').textContent=state.adjustmentWindow>f.windows&&f.windows?
     'Last sample · '+settingText(f)+'.':'';
   }
  }
  if(state.submitted)$('[data-detail]').textContent=state.stage===7?'Readback verified.':
    state.stage===6?'Write result pending release.':
    'Write submitted once. Keep the tag in place.';
  else if(state.operation===OP.write&&!state.active)$('[data-detail]').textContent='No write submitted.';
  if(state.operation===OP.list&&state.stage===9&&!page.length&&(submitted.folder??'')===folder)$('[data-files]').replaceChildren();
  if(state.stage!==7){
   const part=state.rawProgress?.part;
   const selected=state.operation===OP.rawPair&&part?rfidRawPairFile(submitted.name,part):submitted.name;
   if(state.stage===9&&state.operation===OP.rawPair&&part)
    $('[data-detail]').textContent=fileRoot(submitted.archive)+(submitted.folder?submitted.folder+'/':'')+selected;
   if(state.stage===9&&([OP.load,OP.edit,OP.rawAnalyze].includes(state.operation)||(state.operation===OP.rawPair&&part))&&
      (state.fileProblem||[ESP_ERR_NOT_SUPPORTED,ESP_ERR_INVALID_RESPONSE,ESP_ERR_INVALID_SIZE].includes(state.error))){
    inspectPath={operation:'fileInfo',folder:submitted.folder??'',name:selected};
    if(submitted.archive)inspectPath.archive=true;
    $('[data-detail]').textContent=fileRoot(submitted.archive)+(inspectPath.folder?inspectPath.folder+'/':'')+inspectPath.name;
   }
   if(!state.active&&!submitted.fromPath&&[OP.load,OP.edit,OP.rename,OP.delete].includes(state.operation))knownFile=null;
   return;
  }
  const {name,destination,nextCursors}=submitted;
  if(submitted.fromSearch&&state.location&&(state.folderMask&(1<<(state.location.position%RFID_PAGE_SIZE)))){
   $('[data-status]').textContent='The selected file is now a folder. Refresh the list.';
   return;
  }
  if(submitted.fromPath){
   const base=submitted.folder??'',prefix='/sdcard/rfid/'+(base?base+'/':'');
   clearFolders();resetConfirmation();
   if([OP.rename,OP.delete].includes(state.operation))knownFile=null;
   $('[data-detail]').textContent=destination?'Renamed to '+prefix+destination:'Deleted '+prefix+name;
   return;
  }
  if(state.record&&[OP.read,OP.load].includes(state.operation)){
   draftProtocol=null;
   unsavedRead=state.operation===OP.read?{reader:submitted.protocol,protocol:state.record.protocol,
    current:true,edited:false,summary:activityText(state.activity)}:null;
   $('[data-name]').value=state.operation===OP.load?name:'';
   $('[data-destination]').value='';
   $('[data-protocol]').value=String(state.record.protocol);
   $('[data-hex]').value=Array.from(state.record.data,b=>b.toString(16).padStart(2,'0')).join('').toUpperCase();
   const info=session.catalog[state.record.protocol];
   knownFile=state.operation===OP.load?{name,folder,label:info.label??info.name,matchesEditor:true}:null;
   showProtocol(state.brief);
   resetConfirmation();
  }
  if(state.operation===OP.createFolder||state.operation===OP.move){
   clearFolders();resetConfirmation();
   if(state.operation===OP.move){
    if(knownFile&&rfidPathKey(knownFile.folder)===rfidPathKey(submitted.folder)&&
       rfidPathKey(knownFile.name)===rfidPathKey(name))knownFile=null;
    $('[data-detail]').textContent='Moved to /sdcard/rfid/'+(destination?destination+'/':'')+name;
    $('[data-move-source]').value=$('[data-move-folder]').value='';
   }else{
    $('[data-detail]').textContent='Created /sdcard/rfid/'+submitted.folder;
    $('[data-new-folder]').value='';
   }
  }
  if(state.operation===OP.favorites){
   const {position,total}=state.favorite,page=Math.floor(position/RFID_PATH_PAGE_SIZE);
   favorites={paths:state.paths,page,total,more:state.more};
   const rows=$('[data-favorite-files]'),label=$('[data-favorite-label]');
   $('[data-favorite-panel]').open=true;
   $('[data-favorite-action]').value='fileInfo';
   label.hidden=false;rows.replaceChildren();
   label.textContent=total?'Page '+(page+1)+' · '+total+' favorites':'No favorites.';
   for(const [i,path] of favorites.paths.entries()){
    const index=page*RFID_PATH_PAGE_SIZE+i;
    const button=document.createElement('button');
    button.textContent=(index+1)+' · '+(path.folder?path.folder+'/':'')+path.name;
    button.onclick=()=>{
     if(favorites.paths!==state.paths||button.disabled)return;
     const action=$('[data-favorite-action]').value;
     if(['up','down','unpin'].includes(action)){
      $('[data-favorite-action]').value='fileInfo';
      void run({operation:'favorites',favorite:{action},...path});
     }else selectPath(action,path);
    };
    rows.append(button);
    if(index===position){
     button.setAttribute?.('aria-current','true');button.focus?.();
    }
   }
  }
  if(state.operation===OP.search){
   if(search.archive!==submitted.archive||submitted.archive&&search.query!==submitted.query)
    $(submitted.archive?'[data-archive-action]':'[data-match-action]').value='fileInfo';
   search={archive:submitted.archive,query:submitted.query,cursors:nextCursors,paths:state.paths,more:state.more};
   const label=$('[data-match-label]');label.hidden=false;
   const filter=search.archive&&search.query==='.'?'All files':'Results for “'+search.query+'”';
   label.textContent=(search.archive?fileRoot(true)+' · ':'')+filter+' · Page '+search.cursors.length;
   const rows=$('[data-matches]');rows.replaceChildren();
   if(!search.paths.length){
    const empty=document.createElement('p');empty.textContent='No matching files.';rows.append(empty);
   }
   for(const path of search.paths){
    const button=document.createElement('button');
    button.textContent=(path.folder?path.folder+'/':'')+path.name;
    button.onclick=()=>{
     if(search.paths!==state.paths||button.disabled)return;
     if(search.archive){
      const action=$('[data-archive-action]').value;
      if(action==='fileInfo'||(action==='rawAnalyze'&&path.name.toLowerCase().endsWith('.raw')))
       void run({operation:action,archive:true,...path});
      return;
     }
     selectPath($('[data-match-action]').value,path);
    };
    rows.append(button);
   }
  }
  if(state.operation===OP.rawList||state.operation===OP.rawLocate){
   const next=submitted.folder,previous=raw.folder;
   const returning=!submitted.fromSearch&&next.length<previous.length;
   if(submitted.fromSearch){
    rawParents.length=0;
    $('[data-raw-action]').value='fileInfo';
    $('[data-raw-panel]').open=true;
   }else if(returning)rawParents.pop();
   else if(next!==previous)rawParents.push({folder:previous,cursors:raw.cursors});
   if(next!==previous)$('[data-raw-entry]').value='';
   raw={folder:next,cursors:locationCursors(state.location,nextCursors),files:state.files,more:state.more};
   $('[data-raw-folder]').textContent='/sdcard/rfid'+(next?'/'+next:'');
   const rows=$('[data-raw-files]');rows.replaceChildren();
   if(!raw.files.length){
    const empty=document.createElement('p');empty.textContent='No RAW files on this page.';rows.append(empty);
   }
   for(const [i,entry] of raw.files.entries()){
    const folderRow=!!(state.folderMask&(1<<i));
    const button=document.createElement('button');
    button.textContent=(folderRow?'Folder · ':'')+entry;
    button.onclick=()=>{
     if(raw.files!==state.files)return;
     if(folderRow)listRaw(next?next+'/'+entry:entry,['']);
     else selectPath($('[data-raw-action]').value||'rawAnalyze',{folder:next,name:entry});
    };
    rows.append(button);
    if(state.location&&state.location.position%RFID_PAGE_SIZE===i)markLocated(button);
    else if(returning&&folderRow&&previous.split('/').at(-1)===entry)button.focus?.();
   }
  }
  if(state.operation===OP.list||state.operation===OP.locate){
   const nextFolder=submitted.folder??'';
   let returningTo='';
   if(submitted.fromSearch){
    parents.length=0;
    $('[data-file-action]').value='fileInfo';
    $('[data-library]').open=true;
   }
   if(nextFolder!==folder){
    if(!submitted.fromSearch&&nextFolder.length>folder.length){
     parents.push({folder,cursors});
    }else if(nextCursors&&nextCursors===parents.at(-1)?.cursors){
     returningTo=folder.split('/').at(-1);
     parents.pop();
    }else{
     parents.length=0;
    }
    folder=nextFolder;knownFile=null;$('[data-entry]').value='';
    if(!hasUnsaved())$('[data-name]').value='';
    $('[data-destination]').value='';
    resetConfirmation();
   }
   $('[data-folder]').textContent='/sdcard/rfid'+(folder?'/'+folder:'');
   cursors=locationCursors(state.location,nextCursors);
   page=state.files;more=state.more;$('[data-files]').replaceChildren();
   if(!page.length){const empty=document.createElement('p');empty.textContent='No RFID files on this page.';$('[data-files]').append(empty);}
   for(const [index,entry] of page.entries()){
    const isFolder=!!(state.folderMask&(1<<index));
    const button=document.createElement('button');button.textContent=isFolder?'Folder · '+entry:entry;
    button.onclick=()=>{
     if(page!==state.files)return;
     if(isFolder)void run({operation:'list',folder:folder?folder+'/'+entry:entry},['']);
     else selectPath($('[data-file-action]').value||'load',{folder,name:entry});
    };
    $('[data-files]').append(button);
    if(state.location&&state.location.position%RFID_PAGE_SIZE===index)markLocated(button);
    else if(isFolder&&entry===returningTo)button.focus?.();
   }
  }
  if(state.report){
   hasReport=true;
   const saved=state.operation===OP.signal&&name;
   if(saved&&$('[data-report-name]').value===saved)$('[data-report-name]').value='';
   const reviewed=state.operation===OP.info&&knownFile?.matchesEditor&&knownFile.folder===folder&&
    knownFile.name===$('[data-name]').value;
   if([OP.rawAnalyze,OP.fileInfo].includes(state.operation)&&rfidRawPairFile(name))
    pairPath={operation:'rawPair',name,folder:submitted.folder??'',archive:submitted.archive};
   const fileLabel=state.operation===OP.rawPair?'RAW pair':state.operation===OP.rawAnalyze?'RAW file':
    state.operation===OP.fileInfo?'File information':'';
   const header=fileLabel?fileLabel+' · '+fileRoot(submitted.archive)+(submitted.folder?submitted.folder+'/':'')+name+'\n':
    reviewed?'Reviewed file · /sdcard/rfid/'+(folder?folder+'/':'')+knownFile.name+'\n':'';
   $('[data-detail]').textContent=header+state.report+(saved?'\nSaved on microSD: /rfid/'+saved:'');
  }
  if([OP.save,OP.delete,OP.rename,OP.edit].includes(state.operation)){
   clearLibrary();clearSearch();clearFavorites();resetConfirmation();
   if(state.operation===OP.save||state.operation===OP.edit){
    unsavedRead=null;draftProtocol=null;
    const info=session.catalog[submitted.protocol];
    knownFile={name,folder,label:info.label??info.name,matchesEditor:true};
   }else if(state.operation===OP.rename&&knownFile?.name===name&&knownFile.folder===folder){
    knownFile={...knownFile,name:destination};
   }else knownFile=null;
   $('[data-name]').value=state.operation===OP.delete?'':destination||name;
   $('[data-destination]').value='';
   const detail=$('[data-detail]');
   if(state.operation===OP.rename)detail.textContent=name===destination?'Filename unchanged. Existing file verified.':'Renamed to '+destination;
   if(state.operation===OP.edit)detail.textContent='Updated '+name;
   if(state.operation===OP.save)detail.textContent='Saved on microSD: /rfid/'+(folder?folder+'/':'')+name;
   if(state.operation===OP.delete)detail.textContent='Deleted '+name+'. Refresh the library to update its contents.';
  }
 };
 const refresh=async()=>{
  if(busy||closing||disposed||!session.ticket||session.stopping)return;
  busy=true;controls();
  try{
   const state=await session.status();
   if(closing||disposed||(state.active&&session.stopping&&(measuring()||rawAnalysis(state.operation))))return;
   paint(state);
   if(state.active&&!session.stopping)timer=setTimeout(()=>void refresh(),300);
  }
  catch(error){
   if(!closing&&!disposed&&!(session.stopping&&(measuring()||rawAnalysis(session.operation))))
    unconfirmed(error.message);
  }
  finally{busy=false;if(!disposed)controls();}
 };
 const run=async (request,nextCursors,confirmed=false)=>{
  if(initial&&request!==initial&&request!==inspectPath&&request!==pairPath)return;
  if(reportOpen||decision||busy||previewing||closing||disposed||session.attempted||session.pending||session.stopping)return;
  if(hasUnsaved()&&!confirmed&&['read','load'].includes(request.operation)){
   const label=request.operation==='load'?'load the file':unsavedRead?'read again':'read a tag';
   confirmDiscard(label,()=>void run(request,nextCursors,true));
   return;
  }
  resetConfirmation();
  inspectPath=pairPath=null;
  hasReport=false;
  if(!request.fromPath)clearReview();
  if(request.operation==='tune')clearPreview();
  $('[data-adjust-status]').textContent='';
  if(request.operation==='locate'||(request.operation==='list'&&session.catalog[0]?.label!==undefined)){
   request={folder,...request};
  }else if(!request.fromPath&&folder&&['load','save','edit','rename','delete'].includes(request.operation)){
   request={...request,folder};
  }
  if(unsavedRead)unsavedRead.current=false;
  $('[data-feedback]').scrollTop=0;
  submitted={archive:!!request.archive,protocol:request.protocol,name:request.name,destination:request.destination,favorite:request.favorite,
             folder:request.folder,query:request.query,fromSearch:request.fromSearch,fromPath:request.fromPath,nextCursors};
  busy=true;clearTimeout(timer);controls();
  $('[data-detail]').textContent=initial||request.operation==='rawPair'?
   fileRoot(request.archive)+(request.folder?request.folder+'/':'')+request.name:'';
  $('[data-status]').textContent='Starting…';
  inflight=session.start(request);
  if(request.fromPath&&session.pending)clearReview();
  controls();
  try{await inflight;busy=false;if(!closing&&!disposed)await refresh();}
  catch(error){
   if(!closing&&!disposed){
    if(session.attempted)unconfirmed(error.message);
    else $('[data-status]').textContent=error.message;
   }
  }
  finally{busy=false;if(!disposed)controls();}
 };
 const record=operation=>{
  const hex=$('[data-hex]').value.trim();if(!/^(?:[0-9a-fA-F]{2})+$/.test(hex))throw Error('Enter complete hexadecimal bytes.');
  return {operation,protocol:Number($('[data-protocol]').value),data:Uint8Array.from(hex.match(/../g),v=>parseInt(v,16)),timeout:operation==='emulate'?0:30000};
 };
 const wordBytes=(selector,label)=>{
  const value=$('[data-'+selector+']').value.trim();
  if(!/^[0-9a-fA-F]{8}$/.test(value))throw Error('Enter '+label+' as 8 hexadecimal digits.');
  const bytes=new Uint8Array(4);new DataView(bytes.buffer).setUint32(0,Number.parseInt(value,16),true);return bytes;
 };
 const em4305Request=operation=>{
  const name=operation===OP.em4305Write?'em4305Write':'em4305Read';
  const word=Number($('[data-em4305-word]').value);
  if(!Number.isInteger(word)||word<0||word>15)throw Error('Choose an EM4305 word from 0 to 15.');
  const password=wordBytes('em4305-password','the EM4305 password');
  const data=new Uint8Array(name==='em4305Write'?9:5);data.set(password);
  data[4]=word;
  if(name==='em4305Write')data.set(wordBytes('em4305-data','the EM4305 data'),5);
  return {operation:name,protocol:255,target:1,timeout:30000,data};
 };
 const rawCaptureRequest=()=>{
  const name=$('[data-raw-capture-name]').value.trim(),protocol=Number($('[data-raw-capture-mode]').value);
  const suffix=protocol===254?'.psk.raw':'.ask.raw';
  if(!name.toLowerCase().endsWith(suffix))throw Error('Use a filename ending in '+suffix+'.');
  return {operation:'rawCapture',protocol,archive:true,folder:'',name,timeout:30000};
 };
 const action=work=>{try{work();}catch(error){$('[data-status]').textContent=error.message;}};
 const showDeletePreview=()=>{
  const preview=$('[data-delete-preview]');
  preview.textContent='';preview.hidden=true;
  if(!$('[data-delete-confirm]').checked||!knownFile?.matchesEditor||
     knownFile.folder!==folder||knownFile.name!==$('[data-name]').value)return;
  const hex=$('[data-hex]').value.trim();
  if(!/^(?:[0-9a-fA-F]{2})+$/.test(hex))return;
  const bytes=hex.slice(0,DELETE_PREVIEW_BYTES*2).toUpperCase().match(/../g);
  preview.textContent='Last reviewed data · '+bytes.join(' ')+(hex.length>DELETE_PREVIEW_BYTES*2?' ...':'');
  preview.hidden=false;
 };
 $('[data-delete-confirm]').onchange=showDeletePreview;
 const clearRecordDetails=()=>{
  if(session.operation===OP.info){
   $('[data-detail]').textContent='';
   hasReport=false;
   controls();
  }
 };
 const resetConfirmation=()=>{
  $('[data-review-confirm]').checked=false;
  $('[data-move-confirm]').checked=false;
  $('[data-confirm]').checked=false;$('[data-edit-confirm]').checked=false;
  $('[data-em4305-confirm]').checked=false;
  $('[data-delete-confirm]').checked=false;showDeletePreview();
 };
 $('[data-hex]').oninput=()=>{
  if(knownFile)knownFile.matchesEditor=false;
  clearRecordDetails();
  resetConfirmation();
  showProtocol();
  draftProtocol=$('[data-hex]').value.trim()?$('[data-protocol]').value:null;
  if(unsavedRead){unsavedRead.current=false;unsavedRead.edited=true;showReading();}
 };
 $('[data-name]').oninput=()=>{resetConfirmation();clearRecordDetails();showTarget();};
 for(const name of ['target','destination','entry','move-source','move-folder','new-folder'])$(`[data-${name}]`).oninput=resetConfirmation;
 const applyProtocol=()=>{
  if(knownFile)knownFile.matchesEditor=false;
  clearRecordDetails();
  resetConfirmation();showProtocol();$('[data-hex]').value='';
 };
 $('[data-protocol]').onchange=()=>{
  const selected=$('[data-protocol]').value;
  if(!hasUnsaved()){applyProtocol();return;}
  $('[data-protocol]').value=draftProtocol??String(unsavedRead.protocol);
  if(selected===$('[data-protocol]').value)return;
  confirmDiscard('change protocol',()=>{
   $('[data-status]').textContent=draftProtocol===null?'Reading discarded. Choose an action.':'Draft discarded. Choose an action.';
   unsavedRead=null;draftProtocol=null;
   hasReport=false;
   $('[data-detail]').textContent='';
   $('[data-protocol]').value=selected;
   applyProtocol();
   controls();
  });
 };
 $('[data-read]').onclick=()=>void run({operation:'read',protocol:Number($('[data-protocol]').value)});
 $('[data-retry]').onclick=()=>{
  if(unsavedRead)void run({operation:'read',protocol:unsavedRead.reader});
 };
 $('[data-info]').onclick=()=>action(()=>void run(record('info')));
 $('[data-layout]').onclick=()=>action(()=>{
  const protocol=Number($('[data-protocol]').value);
  if(!session.catalog[protocol])throw Error('Select a protocol for the memory plan.');
  void run({operation:'layout',protocol});
 });
 const drive=()=>({hz:Number($('[data-hz]').value),duty:Number($('[data-duty]').value)});
 const clearPreview=()=>{
  previewRevision++;
  $('[data-timer-result]').textContent='';
 };
 for(const name of ['hz','duty','divider','high'])$('[data-'+name+']').oninput=clearPreview;
 const previewTimer=async ticks=>{
  if(previewing||closing||disposed||decision||session.adjusting||session.stopping||
     $('[data-preview-drive]').disabled)return;
  const request=ticks?{divider:Number($('[data-divider]').value),high:Number($('[data-high]').value)}:drive();
  const status=$('[data-timer-result]'),revision=++previewRevision;
  const current=()=>revision===previewRevision&&!disposed&&!closing&&!decision&&!session.stopping;
  previewing=true;controls();status.textContent='Calculating…';
  try{
   const result=await session.previewTimer(request);
   if(!current())return;
   const model=formatRfidTimer(result);
   if(ticks){
    $('[data-hz]').value=String(result.hz);
    $('[data-duty]').value=String(result.duty);
   }else{
    $('[data-divider]').value=String(result.divider);
    $('[data-high]').value=String(result.high);
   }
   status.textContent='Estimate · '+model.hz+' Hz · '+model.dutyPercent+'% duty. '+
    (ticks?'Target filled. ':'')+'Output unchanged.';
  }catch(error){if(current())status.textContent=error.message;}
  finally{previewing=false;if(!disposed)controls();}
 };
 $('[data-preview-drive]').onclick=()=>previewTimer(false);
 $('[data-preview-ticks]').onclick=()=>previewTimer(true);
 $('[data-detect]').onclick=()=>void run({operation:'detect'});
 $('[data-tune]').onclick=()=>void run({operation:'tune',...drive()});
 $('[data-adjust]').onclick=async()=>{
  if(closing||disposed||previewing||session.stopping||session.adjusting||!session.canAdjust)return;
  const next=drive();
  clearPreview();
  submitted.adjustment=null;
  const message=$('[data-adjust-status]');
  message.textContent='Requesting adjustment…';
  try{
   const pending=session.adjust(next);controls();await pending;
   if(!disposed&&!closing&&session.attempted&&!session.stopping){
    submitted.adjustment={...next,after:session.adjustment.after};
    message.textContent='Accepted · '+settingText(next)+'. Waiting for a new sample.';
   }
  }catch(error){
   if(!disposed&&!closing&&!session.stopping)message.textContent=error.message+' Check the measured setting.';
  }finally{if(!disposed)controls();}
 };
 $('[data-config]').onclick=()=>void run({operation:'config',target:1,timeout:0});
 $('[data-em4305-read]').onclick=()=>action(()=>void run(em4305Request(OP.em4305Read)));
 $('[data-em4305-write]').onclick=()=>action(()=>{if(!$('[data-em4305-confirm]').checked)throw Error('Confirm the authenticated EM4305 write first.');resetConfirmation();void run(em4305Request(OP.em4305Write));});
 $('[data-raw-capture]').onclick=()=>action(()=>void run(rawCaptureRequest()));
 $('[data-raw-replay]').onclick=()=>action(()=>void run({operation:'rawEmulate',protocol:255,archive:true,folder:'',name:$('[data-raw-capture-name]').value.trim(),timeout:30000}));
 for(const [mode,protocol] of [['ask',253],['psk',254]]){
  $(`[data-${mode}]`).onclick=()=>void run({operation:'signal',protocol,timeout:2000,name:$('[data-report-name]').value});
 }
 $('[data-rename]').onclick=()=>void run({operation:'rename',name:$('[data-name]').value,destination:$('[data-destination]').value});
 $('[data-edit]').onclick=()=>action(()=>{
  if(!$('[data-edit-confirm]').checked)throw Error('Confirm replacing the file first.');
  resetConfirmation();void run({...record('edit'),name:$('[data-name]').value});
 });
 $('[data-emulate]').onclick=()=>action(()=>void run(record('emulate')));
 $('[data-write]').onclick=()=>action(()=>{if(!$('[data-confirm]').checked)throw Error('Confirm the selected record and blank-tag target first.');const request={...record('write'),target:Number($('[data-target]').value)};$('[data-confirm]').checked=false;void run(request);});
 $('[data-suggest]').onclick=async()=>{
  if(initial||reportOpen||decision||busy||closing||disposed||session.attempted||session.stopping)return;
  const selected=Number($('[data-protocol]').value),style=Number($('[data-name-style]').value);
  if(unsavedRead)unsavedRead.current=false;
  $('[data-feedback]').scrollTop=0;
  busy=true;controls();
  try{
   const name=await session.suggestName(selected,style);
   if(disposed||closing||Number($('[data-protocol]').value)!==selected||
      Number($('[data-name-style]').value)!==style)return;
   $('[data-name]').value=name;
   resetConfirmation();clearRecordDetails();
   $('[data-status]').textContent='Suggested name only. Save creates a new file.';
  }catch(error){if(!disposed&&!closing)$('[data-status]').textContent=error.message;}
  finally{busy=false;if(!disposed)controls();}
 };
 $('[data-save]').onclick=()=>action(()=>void run({...record('save'),name:$('[data-name]').value}));
 $('[data-load]').onclick=()=>void run({operation:'load',name:$('[data-name]').value});
 $('[data-inspect-failure]').onclick=()=>{
  if(inspectPath)void run(inspectPath);
 };
 $('[data-raw-pair]').onclick=()=>{
  if(!pairPath||!hasReport||$('[data-raw-pair]').disabled)return;
  if(reportOpen)toggleReport();
  void run(pairPath);
 };
 $('[data-parent]').onclick=()=>{
  if(!folder)return;
  const parent=parents.at(-1);
  if(!parent){
   void run({operation:'list',folder:folder.split('/').slice(0,-1).join('/')},['']);
   return;
  }
  const previous=parent?.cursors??[''];
  void run({operation:'list',folder:parent?.folder??'',name:previous.at(-1)},previous);
 };
 $('[data-root]').onclick=()=>{if(folder)void run({operation:'list',folder:''},['']);};
 const selectPath=(action,path)=>{
  if(action==='rename'||action==='delete')reviewFile(action,path);
  else if(action==='move')chooseMove(path);
  else if(action==='pin')void run({operation:'favorites',favorite:{action},...path});
  else if(action==='load')void run({operation:'load',name:path.name});
  else if(action==='rawAnalyze')void run({operation:'rawAnalyze',...path});
  else if(action==='open')void run({operation:path.name.toLowerCase().endsWith('.raw')?'rawLocate':'locate',...path,fromSearch:true});
  else void run({operation:'fileInfo',...path});
 };
 const favoritePage=page=>void run({operation:'favorites',favorite:{action:'list',page}});
 $('[data-favorites]').onclick=()=>favoritePage(0);
 $('[data-archive-action]').onchange=$('[data-match-action]').onchange=$('[data-favorite-action]').onchange=controls;
 $('[data-favorite-prev]').onclick=()=>{if(favorites.page)favoritePage(favorites.page-1);};
 $('[data-favorite-next]').onclick=()=>{if(favorites.more)favoritePage(favorites.page+1);};
 const searchPage=(query,cursors,archive=false)=>void run({operation:'search',query,archive,...cursors.at(-1)},cursors);
 $('[data-archive]').onclick=()=>searchPage($('[data-query]').value||'.',[{folder:'',name:''}],true);
 $('[data-search]').onclick=()=>searchPage($('[data-query]').value,[{folder:'',name:''}]);
 $('[data-search-prev]').onclick=()=>{
  if(search.cursors.length>1)searchPage(search.query,search.cursors.slice(0,-1),search.archive);
 };
 $('[data-search-next]').onclick=()=>{
  if(!search.more||!search.paths.length)return;
  if(search.cursors.length*RFID_PATH_PAGE_SIZE>=RFID_SCAN_MAX){
   $('[data-status]').textContent=search.archive?'Archive changed. Search again.':'Library changed. Search again.';return;
  }
  searchPage(search.query,[...search.cursors,search.paths.at(-1)],search.archive);
 };
 const listRaw=(folder,cursors)=>void run({operation:'rawList',folder,name:cursors.at(-1)},cursors);
 const findRaw=name=>void run({operation:'rawLocate',folder:raw.folder,name});
 $('[data-raw-locate]').onclick=()=>findRaw($('[data-raw-entry]').value);
 $('[data-raw-list]').onclick=()=>listRaw(raw.folder,['']);
 $('[data-raw-parent]').onclick=()=>{
  const parent=rawParents.at(-1);
  if(parent)listRaw(parent.folder,parent.cursors);
  else if(raw.folder)listRaw(raw.folder.split('/').slice(0,-1).join('/'),['']);
 };
 $('[data-raw-prev]').onclick=()=>{
  if(raw.cursors.length<2)return;
  if(raw.cursors.at(-2)===null)findRaw(raw.cursors.at(-1));
  else listRaw(raw.folder,raw.cursors.slice(0,-1));
 };
 $('[data-raw-next]').onclick=()=>{if(raw.more&&raw.files.length)listRaw(raw.folder,[...raw.cursors,raw.files.at(-1)]);};
 $('[data-review-next]').oninput=resetConfirmation;
 $('[data-review-cancel]').onclick=()=>{
  if(!review||$('[data-review-cancel]').disabled)return;
  clearReview();controls();$('[data-status]').textContent='File change cancelled.';
 };
 $('[data-review-apply]').onclick=()=>action(()=>{
  if(!review||$('[data-review-apply]').disabled)return;
  if(!$('[data-review-confirm]').checked)throw Error('Confirm the file change first.');
  resetConfirmation();
  const request={...review};
  if(request.operation==='rename'||request.operation==='rawRename'){
   request.destination=$('[data-review-next]').value;
   if(!request.destination||rfidPathKey(request.destination)===rfidPathKey(request.name))
    throw Error('Choose a different filename.');
  }
  void run(request);
 });
 $('[data-mkdir]').onclick=()=>void run({operation:'createFolder',folder:$('[data-new-folder]').value});
 $('[data-move]').onclick=()=>action(()=>{
  if(!$('[data-move-confirm]').checked)throw Error('Confirm moving the file first.');
  resetConfirmation();
  const source=$('[data-move-source]').value,dest=$('[data-move-folder]').value;
  if(!dest)throw Error('Enter a destination folder or / for the library root.');
  const pieces=source.split('/'),name=pieces.pop();
  if(source.startsWith('/'))throw Error('Use a file path relative to /sdcard/rfid.');
  void run({operation:'move',folder:pieces.join('/'),name,destination:dest==='/'?'':dest});
 });
 $('[data-prepare]').onclick=()=>void run({operation:'prepare'});
 $('[data-locate]').onclick=()=>void run({operation:'locate',name:$('[data-entry]').value||$('[data-name]').value});
 $('[data-list]').onclick=()=>void run({operation:'list'},['']);
 $('[data-next]').onclick=()=>{if(busy||closing||!more||!page.length)return;const name=page.at(-1);void run({operation:'list',name},[...cursors,name]);};
 $('[data-prev]').onclick=()=>{
  if(busy||closing||cursors.length<2)return;
  // A jump gives us the last name of the preceding page, without a full cursor history.
  if(cursors.at(-2)===null)void run({operation:'locate',name:cursors.at(-1)});
  else void run({operation:'list',name:cursors.at(-2)},cursors.slice(0,-1));
 };
 $('[data-delete]').onclick=()=>action(()=>{if(!$('[data-delete-confirm]').checked)throw Error('Confirm deletion first.');$('[data-delete-confirm]').checked=false;void run({operation:'delete',name:$('[data-name]').value});});
 const needsFinalResult=()=>session.operation===OP.write||measuring()||submitted?.fromPath||
  [OP.move,OP.createFolder].includes(session.operation)||
  (session.operation===OP.favorites&&submitted?.favorite?.action!=='list');
 const releaseFailed=error=>{
  if(needsFinalResult())unconfirmed(error.message);
  else $('[data-status]').textContent=error.message;
 };
 $('[data-stop]').onclick=async()=>{
  if(reportOpen||decision||closing||disposed||session.stopping)return;
  $('[data-raw-progress]').hidden=true;
  clearPreview();
  clearTimeout(timer);busy=true;
  if(measuring()||rawAnalysis(session.operation)){
   if(measuring())clearLiveMeasurement();
   $('[data-status]').textContent='Releasing RFID operation…';
  }
  try{
   const release=session.stop();
   controls();
   const released=await release;
   if(released&&!disposed&&!closing){
    busy=false;
    if(session.ticket)await refresh();
    else unconfirmed('Released.');
   }
  }
  catch(error){if(!disposed&&!closing)releaseFailed(error);}
  finally{busy=false;if(!disposed)controls();}
 };
 const close=async(confirmed=false)=>{
  if(closing||disposed)return;
  if(reportOpen){toggleReport();return;}
  if(decision){decide(false);return;}
  if(previewing)clearPreview();
  if(hasUnsaved()&&!confirmed&&!busy&&!session.attempted&&!session.pending&&!session.stopping){
   confirmDiscard('close',()=>void close(true));
   return;
  }
  if(measuring())clearLiveMeasurement();
  $('[data-raw-progress]').hidden=true;
  closing=true;clearTimeout(timer);controls();$('[data-status]').textContent='Releasing RFID operation…';
  try{
   const released=await session.stop();
   if(hasUnsaved()&&!confirmed&&!disposed&&link.connected){
    closing=false;
    if(released&&needsFinalResult())unconfirmed('Released.');
    else $('[data-status]').textContent=draftProtocol===null?'Operation stopped. Previous reading is still in the editor.':
      'Operation stopped. Entered data is still in the editor.';
    confirmDiscard('close',()=>void close(true));
    return;
   }
   dismiss();
  }
  catch(error){
   if(disposed||!link.connected)return;
   closing=false;releaseFailed(error);controls();
  }
 };
 $('[data-close]').onclick=()=>void close();
 dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 const retire=()=>{
  if(disposed)return;
  disposed=true;clearTimeout(timer);session.dispose();link.removeEventListener('disconnected',lost);
  hasReport=reportOpen=false;
  $('[data-raw-progress]').hidden=true;
  $('[data-raw-progress]').value=0;
  decision=unsavedRead=draftProtocol=knownFile=submitted=inspectPath=pairPath=null;folder='';parents.length=0;
  clearReview();
  rawParents.length=0;raw={folder:'',cursors:[''],files:[],more:false};
  clearSearch();clearFavorites();$('[data-query]').value='';
  $('[data-raw-files]').replaceChildren();$('[data-raw-folder]').textContent='';
  for(const input of ['hex','name','destination','report-name','new-folder','move-source','move-folder','raw-entry'])$('[data-'+input+']').value='';
  for(const output of ['size','detail','reading','file-target','folder','status','discard-message','adjust-status','timer-result'])
   $('[data-'+output+']').textContent='';
  resetConfirmation();clearLibrary();dialog.remove();finish();
 };
 const dismiss=()=>{
  if(disposed)return;
  dialog.close();
  // The browser can defer the close event while the page is in the background.
  retire();
 };
 const lost=()=>{
  if(disposed)return;
  closing=true;session.dispose();clearTimeout(timer);controls();
  void session.tail.then(dismiss);
 };
 link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',retire,{once:true});
 if(initial){
  $('[data-editor]').hidden=true;
  dialog.setAttribute('data-report-open','true');
  $('[data-close]').textContent='Back to files';
  document.body.append(dialog);dialog.showModal();
  void run(initial);
  return done;
 }
 document.body.append(dialog);dialog.showModal();busy=true;controls();
 inflight=session.loadCatalog({labels:true});
 try{const catalog=await inflight;if(!disposed&&!closing){for(const entry of catalog){const option=document.createElement('option');option.value=String(entry.id);option.textContent=entry.label??entry.name;$('[data-protocol]').append(option);}$('[data-size]').textContent=`${catalog.length} native protocols · choose a protocol to enter manual data`;}}
 catch(error){if(!disposed&&!closing)$('[data-status]').textContent=error.message;}
 finally{busy=false;if(!disposed)controls();}
 await done;
}
