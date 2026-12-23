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

import { FrameReader, Pairing, TYPE, LIMIT } from './protocol.mjs';

const INGRESS_CHUNK = 512;
const POLL_MS = 100;
const PAIR_TIMEOUT_MS = 30000;
const COMMAND_TIMEOUT_MS = 15000;
const REQUEST_TIMEOUT_MS = 5000;
const REOPEN_DELAY_MS = 1000;
const OPEN_RESPONSE_LIMIT = 128;
const PREFIX = '/api/companion/';

export class Connection extends EventTarget {
  #pairing; #reader = new FrameReader(); #token; #controller; #pending;
  #closed = true; #epoch = 0; #sendQueue = Promise.resolve(); #pairResolve; #pairReject;
  #reopenAt = 0;
  get connected() { return !this.#closed && !!this.#pairing?.ready; }

  async open(key) {
    if (!this.#closed) throw new Error('A Companion connection is already open.');
    this.#pairing = new Pairing(key);
    this.#controller = new AbortController();
    this.#reader.reset(); this.#closed = false;
    const epoch = ++this.#epoch;
    this.#sendQueue = Promise.resolve();
    let timer;
    try {
      await waitForReopen(this.#reopenAt - performance.now(), this.#controller.signal);
      if (epoch !== this.#epoch || this.#closed) throw new Error('Connection was cancelled.');
      const response = await this.#request('open', { method: 'POST' });
      const result = JSON.parse(new TextDecoder().decode(await readBounded(response, OPEN_RESPONSE_LIMIT)));
      if (epoch !== this.#epoch) throw new Error('Connection was cancelled.');
      if (!/^[0-9a-f]{32}$/.test(result.session)) throw new Error('Invalid session response.');
      this.#token = result.session;
      const paired = new Promise((resolve, reject) => {
        this.#pairResolve = resolve; this.#pairReject = reject;
        timer = setTimeout(() => reject(new Error('Pairing timed out.')), PAIR_TIMEOUT_MS);
      });
      // Observe rejection while the first send is outstanding.
      paired.catch(() => {});
      void this.#poll();
      await this.#send(this.#pairing.begin());
      await paired;
      if (epoch !== this.#epoch || !this.connected) throw new Error('Connection ended during pairing.');
      this.dispatchEvent(new Event('connected'));
    } catch (error) {
      if (epoch === this.#epoch) await this.close(error);
      throw error;
    } finally {
      clearTimeout(timer);
      if (epoch === this.#epoch) { this.#pairResolve = null; this.#pairReject = null; }
    }
  }

  async saveWebAccount(username, key) {
    const payload = this.#pairing.wrapWebAccount(username, key);
    try { return await this.command(0, 0x8a, payload); }
    finally { payload.fill(0); }
  }

  async command(category, op, payload = new Uint8Array()) {
    if (!this.connected) throw new Error('Connect to Highboy first.');
    if (this.#pending) throw new Error('Wait for the current operation to finish.');
    const epoch = this.#epoch;
    const frame = this.#pairing.command(category, op, payload);
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        if (epoch === this.#epoch) void this.close(new Error('Highboy did not answer. Reconnect before retrying.'));
      }, COMMAND_TIMEOUT_MS);
      this.#pending = { category, op, resolve, reject, timer };
      this.#send(frame).catch(error => { if (epoch === this.#epoch) void this.close(error); });
    });
  }

  async close(reason = new Error('Companion disconnected.')) {
    if (this.#closed) return;
    this.#closed = true; ++this.#epoch;
    // P4 retains a one-second authentication retry floor across HTTP sessions.
    this.#reopenAt = performance.now() + REOPEN_DELAY_MS;
    this.#pairReject?.(reason);
    this.#pairResolve = null; this.#pairReject = null;
    this.#controller.abort();
    if (this.#pending) {
      clearTimeout(this.#pending.timer);
      this.#pending.reject(reason); this.#pending = null;
    }
    const token = this.#token; this.#token = null;
    this.#pairing?.close(); this.#reader.reset();
    this.dispatchEvent(new CustomEvent('disconnected', { detail: reason.message }));
    // The device timeout is the fallback when the network disappears.
    if (token) {
      try {
        await fetch(PREFIX + 'close', { method: 'POST', headers: { Authorization: `Bearer ${token}` },
          cache: 'no-store', credentials: 'omit', keepalive: true, signal: AbortSignal.timeout(2000) });
      } catch { /* Expiry on the device releases an unreachable browser. */ }
    }
  }

  async #request(path, options = {}) {
    const response = await fetch(PREFIX + path, { ...options, cache: 'no-store', credentials: 'omit',
      signal: AbortSignal.any([this.#controller.signal, AbortSignal.timeout(REQUEST_TIMEOUT_MS)]),
      headers: { ...(this.#token ? { Authorization: `Bearer ${this.#token}` } : {}),
        'Content-Type': 'application/octet-stream', ...options.headers } });
    if (!response.ok) {
      if (response.status === 409) throw new Error('Highboy is already controlled by another Companion.');
      if (response.status === 401) throw new Error('Companion session expired. Reconnect.');
      throw new Error(`Highboy connection failed (HTTP ${response.status}).`);
    }
    return response;
  }

  #send(frame) {
    const epoch = this.#epoch;
    const work = this.#sendQueue.then(async () => {
      for (let offset = 0; offset < frame.length; offset += INGRESS_CHUNK) {
        if (this.#closed || epoch !== this.#epoch) throw new Error('Companion disconnected.');
        await this.#request('tx', { method: 'POST', body: frame.slice(offset, offset + INGRESS_CHUNK) });
      }
    });
    this.#sendQueue = work.catch(() => {});
    return work;
  }

  async #poll() {
    const epoch = this.#epoch;
    try {
      while (!this.#closed && epoch === this.#epoch) {
        const response = await this.#request('rx');
        if (response.status !== 204) {
          const bytes = await readBounded(response, LIMIT.HEADER + LIMIT.BODY + LIMIT.MAC);
          if (epoch !== this.#epoch) return;
          for (const frame of this.#reader.push(bytes)) {
            const reply = this.#pairing.accept(frame);
            if (reply) await this.#send(reply);
            if (frame.type === TYPE.READY) this.#pairResolve?.();
            else if (frame.type === TYPE.RESP) {
              const pending = this.#pending;
              if (!pending || frame.category !== pending.category || frame.op !== pending.op || !frame.payload.length)
                throw new Error('Unexpected command response.');
              this.#pending = null; clearTimeout(pending.timer);
              if (frame.payload[0]) {
                const deviceStatus = frame.payload[0];
                const error = new Error(`Operation failed (status ${deviceStatus}).`);
                error.deviceStatus = deviceStatus;
                pending.reject(error);
              } else pending.resolve(frame.payload.slice(1));
            } else if ([TYPE.STREAM, TYPE.LOG].includes(frame.type)) {
              this.dispatchEvent(new CustomEvent(frame.type === TYPE.LOG ? 'log' : 'stream', { detail: frame }));
            }
          }
        } else {
          await new Promise(resolve => setTimeout(resolve, POLL_MS));
        }
      }
    } catch (error) {
      if (!this.#closed && epoch === this.#epoch) await this.close(error);
    }
  }
}

function waitForReopen(milliseconds, signal) {
  if (signal.aborted) return Promise.reject(signal.reason);
  if (milliseconds <= 0) return Promise.resolve();
  return new Promise((resolve, reject) => {
    const cancelled = () => { clearTimeout(timer); reject(signal.reason); };
    const timer = setTimeout(() => {
      signal.removeEventListener('abort', cancelled);
      resolve();
    }, Math.ceil(milliseconds));
    signal.addEventListener('abort', cancelled, {once: true});
  });
}


async function readBounded(response, limit) {
  if (!response.body) return new Uint8Array();
  const reader = response.body.getReader();
  const output = new Uint8Array(limit);
  let size = 0;
  try {
    for (;;) {
      const { value, done } = await reader.read();
      if (done) return output.slice(0, size);
      if (value.length > limit - size) throw new Error('Highboy response exceeded its size limit.');
      output.set(value, size); size += value.length;
    }
  } finally {
    await reader.cancel().catch(() => {});
    reader.releaseLock();
  }
}
