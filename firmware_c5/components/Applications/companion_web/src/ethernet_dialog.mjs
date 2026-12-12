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

import {EthernetSession, ETHERNET_STATES, ETHERNET_STAGES} from './ethernet.mjs';

export async function showEthernetSharing(link) {
  const dialog = document.createElement('dialog'); dialog.className = 'editor-dialog';
  dialog.innerHTML = `<div class="panel-head"><div><h2>Share USB Ethernet</h2>
    <p class="muted">USB uplink → Highboy hotspot</p></div></div>
    <p class="notice">Keep this browser on Highboy Wi-Fi. After starting, replace the USB cable
    with your Ethernet adapter. Hotspot credentials stay unchanged.</p>
    <dl class="details"><div><dt>State</dt><dd data-state>Ready</dd></div>
    <div><dt>Stage</dt><dd data-stage>—</dd></div><div><dt>Hotspot</dt><dd data-ssid>—</dd></div>
    <div><dt>Ethernet IP</dt><dd data-ip>—</dd></div><div><dt>Received</dt><dd data-rx>0 bytes</dd></div>
    <div><dt>Transmitted</dt><dd data-tx>0 bytes</dd></div></dl>
    <p data-status role="status">The adapter and network must provide a working Ethernet uplink.</p>
    <div class="dialog-actions"><button class="primary" data-start>Start sharing</button>
    <button data-stop disabled>Stop sharing</button><button data-close>Close</button></div>`;
  const $ = selector => dialog.querySelector(selector), session = new EthernetSession(link);
  let busy = false, disposed = false, closing = false, stopSent = false, timer, finish;
  const done = new Promise(resolve => { finish = resolve; });
  const controls = () => {
    $('[data-start]').disabled = busy || Boolean(session.ticket) || session.retired;
    $('[data-stop]').disabled = busy || !session.ticket || session.retired;
  };
  const destroy = () => {
    if (disposed) return;
    disposed = true; clearTimeout(timer); session.dispose();
    link.removeEventListener('disconnected', lost); dialog.remove(); finish();
  };
  const lost = () => destroy();
  const schedule = () => {
    clearTimeout(timer);
    if (!disposed && session.ticket) timer = setTimeout(() => void update(), 500);
  };
  const execute = async work => {
    if (busy || disposed) return;
    busy = true; controls();
    try { await work(); }
    catch (error) {
      if (!disposed) { $('[data-status]').textContent = error.message; $('[data-status]').classList.add('error'); }
      closing = false;
    } finally {
      busy = false;
      if (!disposed) {
        controls();
        if (closing && !session.ticket) destroy(); else schedule();
      }
    }
  };
  const update = () => execute(async () => {
    if (closing && !stopSent) { await session.stop(); stopSent = true; }
    const info = await session.status(); if (disposed) return;
    for (const [field, value] of Object.entries({state: ETHERNET_STATES[info.state],
      stage: ETHERNET_STAGES[info.stage], ssid: info.ssid || '—',
      ip: info.ip === '0.0.0.0' ? 'Waiting for DHCP' : info.ip,
      rx: `${info.received.toLocaleString()} bytes`, tx: `${info.transmitted.toLocaleString()} bytes`}))
      $(`[data-${field}]`).textContent = value;
    $('[data-status]').classList.toggle('error', info.error !== 0);
    $('[data-status]').textContent = info.error ?
      `${ETHERNET_STAGES[info.stage]}: 0x${(info.error >>> 0).toString(16).padStart(8, '0')}${info.detail ? ` · ${info.detail}` : ''}` :
      stopSent ? 'Waiting for Highboy to release USB and network resources…' :
      info.state === 5 ? 'Sharing is active. Internet access depends on the Ethernet network.' :
      info.detail || ETHERNET_STATES[info.state];
    if (!info.running) {
      session.ticket = 0; stopSent = false;
      if (closing) destroy();
    }
  });
  $('[data-start]').onclick = () => void execute(async () => {
    $('[data-status]').textContent = 'Starting Ethernet sharing…';
    await session.start();
  });
  $('[data-stop]').onclick = () => void execute(async () => {
    await session.stop(); stopSent = true;
    $('[data-status]').textContent = 'Stopping; waiting for resources to be released…';
  });
  const requestClose = () => {
    closing = true;
    if (!busy && !session.ticket) destroy();
    else if (!busy) void update();
  };
  $('[data-close]').onclick = requestClose;
  dialog.addEventListener('cancel', event => { event.preventDefault(); requestClose(); });
  dialog.addEventListener('close', requestClose);
  link.addEventListener('disconnected', lost);
  document.body.append(dialog); dialog.showModal(); controls();
  await done;
}
