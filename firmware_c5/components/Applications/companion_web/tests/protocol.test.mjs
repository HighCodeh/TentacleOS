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

import test from 'node:test';
import assert from 'node:assert/strict';
import { createHmac, createPublicKey, diffieHellman, generateKeyPairSync, hkdfSync } from 'node:crypto';
import { Pairing, FrameReader, TYPE, LIMIT, concat, encodeFrame, hexKey } from '../src/protocol.mjs';
const psk = 'a5'.repeat(32);
const mac = (key, bytes) => new Uint8Array(createHmac('sha256', key).update(bytes).digest().subarray(0, 16));
const ascii = value => new TextEncoder().encode(value);
const parse = bytes => new FrameReader().push(bytes)[0];

function pair() {
  const client = new Pairing(psk);
  const hello = parse(client.begin());
  const c = hello.payload.slice(0, 49);
  assert.deepEqual(hello.payload.slice(49), mac(hexKey(psk), concat(ascii('tos-host-v2-client'), c)));
  const server = generateKeyPairSync('x25519');
  const rawPublic = server.publicKey.export({ type: 'spki', format: 'der' }).subarray(-32);
  const s = concat(Uint8Array.of(2), new Uint8Array(16).fill(7), rawPublic, new Uint8Array(6).fill(9));
  const transcript = concat(c, s);
  const publicKey = createPublicKey({ key: Buffer.concat([
    Buffer.from('302a300506032b656e032100', 'hex'), c.slice(17)]), format: 'der', type: 'spki' });
  const shared = diffieHellman({ privateKey: server.privateKey, publicKey });
  const derive = label => new Uint8Array(hkdfSync('sha256', shared, hexKey(psk), concat(ascii(label), transcript), 32));
  const tx = derive('tos-host-v2-a2d');
  const rx = derive('tos-host-v2-d2a');
  const ack = encodeFrame(TYPE.ACK, 0, 0, concat(s, mac(hexKey(psk), concat(ascii('tos-host-v2-server'), transcript))));
  const finish = parse(client.accept(parse(ack)));
  assert.equal(finish.type, TYPE.FINISH);
  assert.equal(finish.counter, 1);
  assert.deepEqual(finish.mac, mac(tx, finish.signed.slice(2)));
  client.accept(parse(encodeFrame(TYPE.READY, 0, 0, new Uint8Array(), 1, rx)));
  assert.equal(client.ready, true);
  return {client, tx, rx};
}

test('pairs with independent Node/OpenSSL X25519, HMAC and HKDF', () => {
  const {client, tx, rx} = pair();
  const cmd = parse(client.command(0, 0x46));
  assert.equal(cmd.counter, 2);
  assert.deepEqual(cmd.mac, mac(tx, cmd.signed.slice(2)));
  const response = parse(encodeFrame(TYPE.RESP, 0, 0x46, Uint8Array.of(0, 90), 2, rx));
  client.accept(response);
  assert.throws(() => client.accept(response), /authentication/);
  client.close(); assert.equal(client.ready, false);
  assert.throws(() => client.command(0, 0x46), /Connect/);
});

test('rejects modified response, foreign key and pre-auth commands', () => {
  const {client, rx} = pair();
  const response = encodeFrame(TYPE.RESP, 0, 0x46, Uint8Array.of(0, 90), 2, rx);
  response[14] ^= 1;
  assert.throws(() => client.accept(parse(response)), /authentication/);
  assert.throws(() => new Pairing('wrong'), /64/);
  assert.throws(() => new Pairing(psk).command(0, 1), /Connect/);
});

test('fragmented input, multiple messages and bounded malformed headers', () => {
  const frame = encodeFrame(TYPE.RESP, 0, 0x46, Uint8Array.of(0, 70));
  for (let split = 0; split < frame.length; split++) {
    const reader = new FrameReader();
    assert.equal(reader.push(frame.slice(0, split)).length, 0);
    assert.equal(reader.push(frame.slice(split)).length, 1);
  }
  assert.equal(new FrameReader().push(concat(frame, frame)).length, 2);
  const invalid = frame.slice(); invalid[8] = 0xff; invalid[9] = 0xff;
  assert.throws(() => new FrameReader().push(invalid), /size/);
  assert.throws(() => new FrameReader().push(new Uint8Array(5000)), /Oversized/);
  assert.throws(() => encodeFrame(TYPE.CMD, 0, 1, new Uint8Array(LIMIT.BODY)), /limit/);
});

test('account verifier wrapping matches independent HKDF and varies with nonce/session',()=>{
 const {client,tx}=pair(), key='42'.repeat(32);
 const first=client.wrapWebAccount('octobit',key), second=client.wrapWebAccount('octobit',key);
 assert.equal(first.length,97); assert.equal(new TextDecoder().decode(first.slice(0,7)),'octobit');
 assert.ok(first.slice(7,33).every(value=>value===0));
 const mask=new Uint8Array(hkdfSync('sha256',tx,first.slice(33,65),ascii('highboy-web-account-v1'),32));
 assert.deepEqual(first.slice(65).map((value,i)=>value^mask[i]),hexKey(key));
 assert.notDeepEqual(first.slice(65),hexKey(key));assert.notDeepEqual(first,second);
 assert.throws(()=>client.wrapWebAccount('bad user',key));
 client.close();assert.throws(()=>client.wrapWebAccount('octobit',key));
});
