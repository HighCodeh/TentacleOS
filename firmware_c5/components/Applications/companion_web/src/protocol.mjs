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

import { x25519 } from '@noble/curves/ed25519';
import { sha256 } from '@noble/hashes/sha256';
import { hmac } from '@noble/hashes/hmac';
import { hkdf } from '@noble/hashes/hkdf';

export const TYPE = Object.freeze({ CMD: 1, RESP: 2, STREAM: 3, LOG: 4,
  HELLO: 0x10, ACK: 0x11, FINISH: 0x12, READY: 0x13 });
export const LIMIT = Object.freeze({ HEADER: 10, MAC: 16, BODY: 4070, KEY: 32,
  NONCE: 16, COUNTER: 0xffffffff });
const text = new TextEncoder();
const AUTH = 1;
const PAIR_VERSION = 2;
const CLIENT_CONTEXT = 'tos-host-v2-client';
const SERVER_CONTEXT = 'tos-host-v2-server';
const TX_CONTEXT = 'tos-host-v2-a2d';
const RX_CONTEXT = 'tos-host-v2-d2a';

export function concat(...parts) {
  const result = new Uint8Array(parts.reduce((sum, part) => sum + part.length, 0));
  let offset = 0;
  for (const part of parts) { result.set(part, offset); offset += part.length; }
  return result;
}

function equal(left, right) {
  if (left.length !== right.length) return false;
  let mismatch = 0;
  for (let index = 0; index < left.length; index++) mismatch |= left[index] ^ right[index];
  return mismatch === 0;
}

export function hexKey(value) {
  if (!/^[0-9a-f]{64}$/i.test(value)) throw new Error('Pairing key must contain 64 hexadecimal characters.');
  return Uint8Array.from(value.match(/../g), pair => Number.parseInt(pair, 16));
}

export function encodeFrame(type, category, op, payload = new Uint8Array(), counter = 0, key = null) {
  const body = concat(Uint8Array.of(type, category, op), payload);
  if (body.length > LIMIT.BODY) throw new Error('Frame exceeds the transport limit.');
  const header = Uint8Array.of(0x48, 0x42, 1, key ? AUTH : 0, 0, 0, 0, 0, 0, 0);
  const view = new DataView(header.buffer);
  view.setUint32(4, counter, true);
  view.setUint16(8, body.length, true);
  const frame = concat(header, body);
  return key ? concat(frame, hmac(sha256, key, frame.subarray(2)).slice(0, LIMIT.MAC)) : frame;
}

export class FrameReader {
  #buffer = new Uint8Array();
  reset() { this.#buffer.fill(0); this.#buffer = new Uint8Array(); }
  push(bytes) {
    // HTTP RX is bounded; reject a peer trying to grow the accumulator indefinitely.
    if (bytes.length > LIMIT.BODY + LIMIT.HEADER + LIMIT.MAC) throw new Error('Oversized receive chunk.');
    this.#buffer = concat(this.#buffer, bytes);
    const frames = [];
    while (this.#buffer.length >= LIMIT.HEADER) {
      const buffer = this.#buffer;
      if (buffer[0] !== 0x48 || buffer[1] !== 0x42 || buffer[2] !== 1 || (buffer[3] & ~AUTH))
        throw new Error('Invalid Companion frame.');
      const view = new DataView(buffer.buffer, buffer.byteOffset, buffer.byteLength);
      const size = view.getUint16(8, true);
      if (size < 3 || size > LIMIT.BODY) throw new Error('Invalid Companion frame size.');
      const signedSize = LIMIT.HEADER + size;
      const total = signedSize + (buffer[3] & AUTH ? LIMIT.MAC : 0);
      if (buffer.length < total) break;
      frames.push({ type: buffer[10], category: buffer[11], op: buffer[12],
        counter: view.getUint32(4, true), authenticated: !!(buffer[3] & AUTH),
        payload: buffer.slice(13, signedSize), signed: buffer.slice(0, signedSize),
        mac: buffer.slice(signedSize, total) });
      this.#buffer = buffer.slice(total);
    }
    return frames;
  }
}

export class Pairing {
  #psk; #private; #client; #tx; #rx; #txCounter = 0; #rxCounter = 0;
  #state = 'idle'; #started = 0;
  constructor(key) { this.#psk = hexKey(key); }
  get ready() { return this.#state === 'ready'; }
  begin() {
    if (this.#state !== 'idle') throw new Error('Pairing has already started.');
    this.#private = crypto.getRandomValues(new Uint8Array(LIMIT.KEY));
    const nonce = crypto.getRandomValues(new Uint8Array(LIMIT.NONCE));
    this.#client = concat(Uint8Array.of(PAIR_VERSION), nonce, x25519.getPublicKey(this.#private));
    const proof = hmac(sha256, this.#psk, concat(text.encode(CLIENT_CONTEXT), this.#client)).slice(0, LIMIT.MAC);
    this.#state = 'hello'; this.#started = performance.now();
    return encodeFrame(TYPE.HELLO, 0, 0, concat(this.#client, proof));
  }
  accept(frame) {
    if (this.#state !== 'ready' && performance.now() - this.#started > 30000)
      throw new Error('Pairing timed out.');
    if (this.#state === 'hello') {
      if (frame.type !== TYPE.ACK || frame.authenticated || frame.category || frame.op ||
          frame.payload.length !== 71 || frame.payload[0] !== PAIR_VERSION)
        throw new Error('Invalid pairing response.');
      const server = frame.payload.slice(0, 55);
      const transcript = concat(this.#client, server);
      const proof = hmac(sha256, this.#psk, concat(text.encode(SERVER_CONTEXT), transcript)).slice(0, LIMIT.MAC);
      if (!equal(proof, frame.payload.slice(55))) throw new Error('Pairing key does not match this Highboy.');
      const shared = x25519.getSharedSecret(this.#private, server.slice(17, 49));
      this.#tx = hkdf(sha256, shared, this.#psk, concat(text.encode(TX_CONTEXT), transcript), LIMIT.KEY);
      this.#rx = hkdf(sha256, shared, this.#psk, concat(text.encode(RX_CONTEXT), transcript), LIMIT.KEY);
      shared.fill(0); this.#private.fill(0); this.#psk.fill(0);
      this.#state = 'finish';
      return this.#send(TYPE.FINISH, 0, 0, new Uint8Array());
    }
    if (!['finish', 'ready'].includes(this.#state) || !frame.authenticated ||
        frame.counter <= this.#rxCounter || !equal(hmac(sha256, this.#rx, frame.signed.subarray(2)).slice(0, LIMIT.MAC), frame.mac))
      throw new Error('Companion authentication failed.');
    this.#rxCounter = frame.counter;
    if (this.#state === 'finish') {
      if (frame.type !== TYPE.READY || frame.category || frame.op || frame.payload.length)
        throw new Error('Pairing was not confirmed.');
      this.#state = 'ready';
    } else if (![TYPE.RESP, TYPE.STREAM, TYPE.LOG].includes(frame.type)) {
      throw new Error('Unexpected authenticated message.');
    }
    return null;
  }
  wrapWebAccount(username, key) {
    if (!this.ready) throw new Error('Log in to Highboy first.');
    if (!/^[A-Za-z0-9_.-]{1,32}$/.test(username)) throw new Error('Invalid username.');
    const record = new Uint8Array(97), raw = hexKey(key);
    record.set(text.encode(username));
    const nonce = crypto.getRandomValues(new Uint8Array(32)); record.set(nonce, 33);
    const mask = hkdf(sha256, this.#tx, nonce, text.encode('highboy-web-account-v1'), 32);
    for (let i = 0; i < 32; i++) record[65 + i] = raw[i] ^ mask[i];
    raw.fill(0); mask.fill(0); return record;
  }
  command(category, op, payload = new Uint8Array()) {
    if (!this.ready) throw new Error('Connect to Highboy first.');
    return this.#send(TYPE.CMD, category, op, payload);
  }
  #send(type, category, op, payload) {
    if (this.#txCounter >= LIMIT.COUNTER) throw new Error('Reconnect to refresh session keys.');
    return encodeFrame(type, category, op, payload, ++this.#txCounter, this.#tx);
  }
  close() {
    for (const value of [this.#psk, this.#private, this.#client, this.#tx, this.#rx]) value?.fill(0);
    this.#state = 'closed';
  }
}
