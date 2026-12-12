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
import {readHotspotPreset,saveHotspotPreset} from './hotspot.mjs';
export async function showHotspotSettings(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog';dialog.innerHTML=`<div class="panel-head"><div><h2>Hotspot preferences</h2><p class="muted">Saved configuration · applies after restart</p></div></div><p class="notice">The current hotspot stays connected. After saving, restart Highboy and join the new network. Saved passwords are never sent to this page.</p><form class="form"><fieldset data-fields disabled><label>Network name<input data-ssid maxlength="32" required></label><label>Security<select data-security><option value="0">Keep saved password / security</option><option value="1">Set WPA2 password</option><option value="2">Open network</option></select></label><label>New password<input data-password type="password" autocomplete="new-password" maxlength="63" disabled></label><label>Maximum clients<input data-clients type="number" min="1" max="8" step="1" required></label><label>Hotspot IPv4 address<input data-ip maxlength="15" required></label><button type="submit" class="primary">Save for next restart</button></fieldset></form><p data-status role="status">Loading saved preferences…</p><div class="dialog-actions"><button data-refresh>Refresh preferences</button><button data-close>Close</button></div>`;
 const $=selector=>dialog.querySelector(selector);let busy=false,disposed=false,loaded=false,finish;
 const done=new Promise(resolve=>finish=resolve),status=$('[data-status]');
 const controls=()=>{$('[data-fields]').disabled=busy||!loaded;$('[data-refresh]').disabled=busy;$('[data-password]').disabled=busy||$('[data-security]').value!=='1';};
 const execute=async work=>{if(busy||disposed)return;busy=true;controls();try{await work();if(!disposed)status.classList.remove('error');}catch(error){if(!disposed){status.textContent=error.message;status.classList.add('error');}}finally{busy=false;if(!disposed)controls();}};
 const refresh=()=>execute(async()=>{const config=await readHotspotPreset(link);if(disposed)return;$('[data-ssid]').value=config.ssid;$('[data-clients]').value=String(config.maxClients);$('[data-ip]').value=config.ip;$('[data-security]').value='0';$('[data-password]').value='';loaded=true;status.textContent=config.hasPassword?'Saved security: WPA2 password.':'Saved security: open network.';});
 $('form').onsubmit=event=>{event.preventDefault();void execute(async()=>{const mode=Number($('[data-security]').value);if(mode===2&&!await confirmAction(link,{title:'Save an open hotspot?',message:'Anyone nearby can join this hotspot without a Wi-Fi password.',accept:'Save open hotspot'}))return;if(disposed)return;status.textContent='Saving preferences…';const saved=await saveHotspotPreset(link,{ssid:$('[data-ssid]').value,passwordMode:mode,password:mode===1?$('[data-password]').value:'',maxClients:Number($('[data-clients]').value),ip:$('[data-ip]').value},{isCancelled:()=>disposed});if(saved&&!disposed){$('[data-password]').value='';$('[data-security]').value='0';status.textContent='Saved. Restart Highboy to use these hotspot settings.';}});};
 $('[data-security]').onchange=controls;$('[data-refresh]').onclick=()=>void refresh();$('[data-close]').onclick=()=>dialog.close();const lost=()=>dialog.close();link.addEventListener('disconnected',lost);
 dialog.addEventListener('close',()=>{disposed=true;$('[data-password]').value='';link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});document.body.append(dialog);dialog.showModal();void refresh();await done;
}
