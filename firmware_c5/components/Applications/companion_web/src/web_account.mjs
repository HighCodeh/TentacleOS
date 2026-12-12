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

import { pbkdf2Async } from '@noble/hashes/pbkdf2';
import { sha256 } from '@noble/hashes/sha256';

export const WEB_ACCOUNT = Object.freeze({ USER: 33, KEY: 32, ROUNDS: 100000, GET: 0x89, SET: 0x8a });
export function validateUsername(username) {
  if (typeof username !== 'string' || !/^[A-Za-z0-9_.-]{1,32}$/.test(username))
    throw Error('Use 1–32 letters, numbers, dots, underscores or hyphens for the username.');
  return username;
}
export async function webLoginKey(username, password) {
  validateUsername(username);
  const bytes = new TextEncoder().encode(password);
  if (typeof password !== 'string' || bytes.length < 1 || bytes.length > 128)
    throw Error('Password must contain 1–128 UTF-8 bytes.');
  try {
    const key = await pbkdf2Async(sha256, bytes,
      new TextEncoder().encode('highboy-web-login-v1:' + username),
      {c: WEB_ACCOUNT.ROUNDS, dkLen: WEB_ACCOUNT.KEY});
    try { return Array.from(key, value => value.toString(16).padStart(2, '0')).join(''); }
    finally { key.fill(0); }
  } finally { bytes.fill(0); }
}
export function parseWebUsername(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length !== WEB_ACCOUNT.USER)
    throw Error('Invalid WebUI account response.');
  const end = bytes.indexOf(0);
  if (end < 1 || bytes.subarray(end).some(value => value !== 0))
    throw Error('Invalid WebUI account response.');
  return validateUsername(new TextDecoder('utf-8', {fatal: true}).decode(bytes.subarray(0, end)));
}

export async function showWebAccount(link) {
  if (!link.connected) throw Error('Log in to Highboy first.');
  const dialog = document.createElement('dialog'); dialog.className = 'editor-dialog';
  dialog.innerHTML = '<div class="panel-head"><div><h2>WebUI account</h2><p>Saved in internal flash, independently of the microSD.</p></div></div><form class="form"><label>Username<input name="username" autocomplete="username" maxlength="32" required disabled></label><label>New password<input name="password" type="password" autocomplete="new-password" maxlength="128" required disabled></label><label>Confirm password<input name="confirm" type="password" autocomplete="new-password" maxlength="128" required disabled></label><p data-status role="status">Reading account…</p><div class="dialog-actions"><button type="button" data-close>Close</button><button type="submit" data-save disabled>Save account</button></div></form>';
  const $ = selector => dialog.querySelector(selector);
  let pending = true, retired = false, finish;
  const done = new Promise(resolve => { finish = resolve; });
  const current = () => !retired && link.connected && dialog.isConnected;
  const close = () => { retired = true; dialog.close(); };
  const disconnect = () => close();
  dialog.addEventListener('close', () => {
    retired = true; link.removeEventListener('disconnected', disconnect);
    $('[name=password]').value = $('[name=confirm]').value = '';
    dialog.remove(); if (!pending) finish();
  }, {once: true});
  dialog.addEventListener('cancel', event => { event.preventDefault(); close(); });
  $('[data-close]').onclick = close;
  link.addEventListener('disconnected', disconnect);
  $('form').onsubmit = async event => {
    event.preventDefault(); if (pending || !current()) return;
    const username = $('[name=username]').value, password = $('[name=password]').value;
    if (password !== $('[name=confirm]').value) { $('[data-status]').textContent = 'Passwords do not match.'; return; }
    pending = true; $('[data-save]').disabled = true;
    $('[data-status]').textContent = 'Saving account to flash…';
    $('[name=password]').value = $('[name=confirm]').value = '';
    try {
      const key = await webLoginKey(username, password);
      if (!current()) return;
      await link.saveWebAccount(username, key);
      if (!current()) return;
      $('[data-status]').textContent = 'Account saved. Use the new username and password next time you log in.';
    } catch (error) { if (current()) $('[data-status]').textContent = error.message; }
    finally { pending = false; if (current()) $('[data-save]').disabled = false; if (retired) finish(); }
  };
  document.body.append(dialog); dialog.showModal();
  try {
    const username = parseWebUsername(await link.command(0, WEB_ACCOUNT.GET));
    if (current()) {
      $('[name=username]').value = username;
      for (const input of dialog.querySelectorAll('input')) input.disabled = false;
      $('[data-save]').disabled = false;
      $('[data-status]').textContent = 'Changing this account does not change the BLE/USB pairing key.';
    }
  } catch (error) { if (current()) $('[data-status]').textContent = error.message; }
  finally { pending = false; if (retired) finish(); }
  await done;
}
