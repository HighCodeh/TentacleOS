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

import {readWiFiRegions, readWiFiRegion, applyWiFiRegion} from './wifi_region.mjs';

export async function showWiFiRegion(link) {
  const dialog = document.createElement('dialog');
  dialog.className = 'editor-dialog wifi-region-dialog';
  dialog.innerHTML = `<div class="panel-head"><div><h2>Wi-Fi region</h2><p class="muted">Choose where you are using Highboy</p></div></div><p class="notice">The region sets the available channels and is saved on Highboy. Hotspot and DFS limits still apply. Stop radio operations and disconnect the uplink before changing it.</p><form class="form"><fieldset data-fields disabled><label>Country or region<select data-region required></select></label><button class="primary" type="submit">Apply region</button></fieldset></form><p data-current></p><p data-channels class="muted"></p><p data-status role="status">Reading regions…</p><div class="dialog-actions"><button data-refresh>Refresh</button><button data-close>Close</button></div>`;
  const $ = selector => dialog.querySelector(selector);
  let busy = false, disposed = false, loaded = false, regions = [], finish;
  const done = new Promise(resolve => {finish = resolve;});
  const controls = () => {
    $('[data-fields]').disabled = busy || !loaded;
    $('[data-refresh]').disabled = busy;
  };
  const render = state => {
    $('[data-region]').value = state.code;
    $('[data-current]').textContent = `Current region: ${state.code}${state.automatic ? ' · automatic policy' : ' · selected country'}`;
    const channels = state.channelMask ? state.channels5G.join(', ') : 'According to the selected region';
    $('[data-channels]').textContent = `2.4 GHz: ${state.firstChannel}–${state.lastChannel}. 5 GHz: ${channels}. Availability also depends on the operation.`;
  };
  const execute = async work => {
    if (busy || disposed) return;
    busy = true; controls();
    try {await work(); if (!disposed) $('[data-status]').classList.remove('error');}
    catch (error) {
      if (!disposed) {$('[data-status]').textContent = error.message; $('[data-status]').classList.add('error');}
    } finally {
      busy = false;
      if (disposed) finish(); else controls();
    }
  };
  const refresh = () => execute(async () => {
    loaded = false;
    const catalog = await readWiFiRegions(link, {isCancelled: () => disposed});
    if (disposed || catalog === null) return;
    const state = await readWiFiRegion(link);
    if (disposed) return;
    if (!catalog.some(item => item.code === state.code)) throw new Error('Current region is not in the device catalog.');
    regions = catalog;
    const options = regions.map(item => {
      const option = document.createElement('option'); option.value = item.code;
      option.textContent = `${item.name} (${item.code})`; return option;
    });
    $('[data-region]').replaceChildren(...options);
    render(state); loaded = true;
    $('[data-status]').textContent = 'Select your current country, then apply.';
  });
  $('form').onsubmit = event => {
    event.preventDefault();
    void execute(async () => {
      const code = $('[data-region]').value;
      if (!loaded || !regions.some(item => item.code === code)) throw new Error('Select a supported region.');
      $('[data-status]').textContent = 'Applying region…';
      const state = await applyWiFiRegion(link, code);
      if (disposed) return;
      render(state); $('[data-status]').textContent = 'Region applied and saved.';
    });
  };
  $('[data-refresh]').onclick = () => void refresh();
  $('[data-close]').onclick = () => dialog.close();
  const lost = () => dialog.close();
  link.addEventListener('disconnected', lost);
  dialog.addEventListener('close', () => {
    disposed = true; link.removeEventListener('disconnected', lost); dialog.remove();
    if (!busy) finish();
  }, {once: true});
  document.body.append(dialog); dialog.showModal(); void refresh();
  await done;
}
