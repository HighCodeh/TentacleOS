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
import {EthernetSession, parseEthernetStatus} from '../src/ethernet.mjs';
function status(ticket = 7) {
  const data = new Uint8Array(185), view = new DataView(data.buffer);
  data.set([1, 1, 5, 11]); view.setUint32(4, ticket, true);
  data.set([192, 168, 1, 25], 12); view.setUint32(16, 1234, true);
  data.set(new TextEncoder().encode('Highboy <AP>'), 24); return data;
}
class Link extends EventTarget {
  connected = true; calls = [];
  async command(category, op, payload) {
    this.calls.push({category, op, payload});
    return op === 0x80 ? Uint8Array.of(7, 0, 0, 0) : status();
  }
  async close() { this.connected = false; this.dispatchEvent(new Event('disconnected')); }
}
test('Ethernet status decodes exact wire layout and rejects malformed/ticket mismatches', () => {
  assert.deepEqual(parseEthernetStatus(status(), 7), {running:true, state:5, stage:11,
    error:0, ip:'192.168.1.25', received:1234, transmitted:0, ssid:'Highboy <AP>', detail:''});
  for (const [offset, value] of [[0,2],[1,2],[2,8],[3,16]]) {
    const data=status();data[offset]=value;assert.throws(()=>parseEthernetStatus(data,7));
  }
  assert.throws(()=>parseEthernetStatus(status().subarray(1),7));
  assert.throws(()=>parseEthernetStatus(status(),8));
});
test('Ethernet session starts once and uses ticket for status/stop', async () => {
  const link=new Link(), session=new EthernetSession(link);
  assert.equal(await session.start(),7);
  await assert.rejects(session.start(),/Stop the current/);
  assert.equal((await session.status()).received,1234);await session.stop();
  assert.deepEqual(link.calls.map(x=>[x.category,x.op]),[[0x15,0x80],[0x15,0x81],[0x15,0x82]]);
  assert.deepEqual([...link.calls[2].payload],[7,0,0,0]);session.dispose();
});
test('Ethernet session never replays a mutation after disconnect/reconnect', async () => {
  const link=new Link(), session=new EthernetSession(link);
  await session.start();await link.close();link.connected=true;
  await assert.rejects(session.stop(),/Reconnect/);assert.equal(link.calls.length,1);session.dispose();
});
test('Ethernet late start reply is discarded after disconnect even when reconnected', async () => {
  const link=new Link();let resolve;
  link.command=()=>new Promise(done=>{resolve=done;});
  const session=new EthernetSession(link), pending=session.start();
  await assert.rejects(session.start(),/pending/);
  await link.close();link.connected=true;resolve(Uint8Array.of(7,0,0,0));
  await assert.rejects(pending,/connection ended/);assert.equal(session.ticket,0);session.dispose();
});
test('Malformed accepted-start reply retires the transport rather than retrying', async () => {
  const link=new Link();link.command=async()=>new Uint8Array(4);
  const session=new EthernetSession(link);
  await assert.rejects(session.start(),/Invalid Ethernet start/);
  assert.equal(link.connected,false);assert.equal(session.retired,true);session.dispose();
});
