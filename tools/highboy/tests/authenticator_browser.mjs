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

import {spawn} from 'node:child_process';
import {mkdtemp, readFile, writeFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {once} from 'node:events';

const [chrome, url, artifacts] = process.argv.slice(2);
if (!chrome || !url || !artifacts) throw new Error('Expected Chrome, local RP URL and artifacts directory');
const profile = await mkdtemp(join(tmpdir(), 'hb-auth-browser-'));
const child = spawn(chrome, ['--headless=new', '--no-first-run', '--no-default-browser-check',
  '--disable-background-networking', '--disable-component-update', '--disable-sync',
  '--disable-gpu', '--remote-debugging-port=0', `--user-data-dir=${profile}`, 'about:blank'],
  {stdio:['ignore','ignore','pipe']});
let spawnError;
child.on('error', error => { spawnError = error; });
const stopped = new Promise(resolve => child.once('close', resolve));
let stderr = '', socket, serial = 0;
child.stderr.on('data', data => { stderr = (stderr + data).slice(-8192); });
const pending = new Map(), errors = [];
async function until(check, milliseconds = 60000) {
  const end = Date.now() + milliseconds;
  while (Date.now() < end) {
    if (spawnError) throw spawnError;
    if (child.exitCode !== null || child.signalCode !== null) throw new Error(`Chrome exited: ${stderr}`);
    const value = await check(); if (value) return value;
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  throw new Error('Browser test deadline exceeded');
}
function command(method, params = {}) {
  return new Promise((resolve, reject) => {
    const id = ++serial;
    const timer = setTimeout(() => { pending.delete(id); reject(new Error(`CDP timeout: ${method}`)); }, 35000);
    pending.set(id, {resolve, reject, timer}); socket.send(JSON.stringify({id, method, params}));
  });
}
async function evaluate(expression) {
  const result = await command('Runtime.evaluate', {expression, returnByValue:true, awaitPromise:true});
  if (result.exceptionDetails) throw new Error(JSON.stringify(result.exceptionDetails));
  return result.result.value;
}
try {
  const port = await until(async () => {
    try { return (await readFile(join(profile, 'DevToolsActivePort'), 'utf8')).split('\n')[0]; }
    catch (error) { if (error.code !== 'ENOENT') throw error; }
  }, 15000);
  const targets = await (await fetch(`http://127.0.0.1:${port}/json/list`,
    {signal:AbortSignal.timeout(5000)})).json();
  const target = targets.find(item => item.type === 'page');
  if (!target) throw new Error('Chrome page missing');
  socket = new WebSocket(target.webSocketDebuggerUrl);
  await once(socket, 'open', {signal:AbortSignal.timeout(5000)});
  socket.addEventListener('message', event => {
    const result = JSON.parse(event.data);
    if (result.method === 'Runtime.exceptionThrown') errors.push(result.params.exceptionDetails);
    const waiter = pending.get(result.id);
    if (waiter) {
      pending.delete(result.id); clearTimeout(waiter.timer);
      result.error ? waiter.reject(new Error(JSON.stringify(result.error))) : waiter.resolve(result.result);
    }
  });
  await command('Runtime.enable'); await command('Page.enable');
  await command('Emulation.setDeviceMetricsOverride', {width:1200,height:1000,deviceScaleFactor:1,mobile:false});
  await command('Page.navigate', {url});
  await until(() => evaluate("document.querySelector('#run') !== null"), 15000);
  await evaluate("document.querySelector('#run').click()");
  const result = await until(() => evaluate('window.highboyResult'));
  const screenshot = await command('Page.captureScreenshot', {format:'png', captureBeyondViewport:true});
  const evidence = {browser:(await command('Browser.getVersion')).product,
    transport:'explicit localhost adapter to production C CTAP; no native browser USB', result, errors};
  await writeFile(join(artifacts, 'webauthn.png'), Buffer.from(screenshot.data, 'base64'));
  await writeFile(join(artifacts, 'webauthn.json'), JSON.stringify(evidence, null, 2) + '\n');
  const notice = (await readFile(new URL(import.meta.url), 'utf8')).split("import {spawn}")[0];
  for (const name of ['webauthn.png', 'webauthn.json']) await writeFile(join(artifacts, name + '.license'), notice);
  if (!result.ok || result.checks !== 5 || errors.length) throw new Error(JSON.stringify(evidence));
  console.log(`PASS: ${evidence.browser} local page: registration, two login modes, process restart and replay rejection; production C adapter`);
} finally {
  if (socket) socket.close();
  for (const waiter of pending.values()) clearTimeout(waiter.timer);
  child.kill('SIGTERM');
  const force = setTimeout(() => child.kill('SIGKILL'), 5000);
  await stopped; clearTimeout(force);
  await rm(profile, {recursive:true, force:true});
}
