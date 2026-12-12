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

const CATEGORY = 0x15;
const START = 0x80, STATUS = 0x81, STOP = 0x82;
const STATUS_BYTES = 185;
export const ETHERNET_STATES = ['Idle', 'Unplug USB from the computer', 'Waiting for adapter',
  'Waiting for Ethernet link', 'Obtaining an IP address', 'Sharing Ethernet', 'Stopping', 'Error'];
export const ETHERNET_STAGES = ['Power lease', 'USB ownership', 'USB-C source role',
  'USB host driver', 'USB routing', 'USB-C attachment', 'USB power output',
  'Battery / boost check', 'Adapter setup', 'C5 radio reservation', 'C5 DHCP / router',
  'Packet forwarding', 'Reading packets from C5', 'Forwarding to C5',
  'USB packet transmission', 'Hotspot configuration'];
const decoder = new TextDecoder();
const text = data => decoder.decode(data.subarray(0, data.indexOf(0) < 0 ? data.length : data.indexOf(0)));
export function parseEthernetStatus(data, ticket) {
  if (!(data instanceof Uint8Array) || data.length !== STATUS_BYTES || data[0] !== 1 ||
      data[1] > 1 || data[2] >= ETHERNET_STATES.length || data[3] >= ETHERNET_STAGES.length)
    throw new Error('Invalid Ethernet status from Highboy.');
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  if (!ticket || view.getUint32(4, true) !== ticket) throw new Error('Ethernet session changed.');
  return {running: Boolean(data[1]), state: data[2], stage: data[3],
    error: view.getInt32(8, true), ip: [...data.subarray(12, 16)].join('.'),
    received: view.getUint32(16, true), transmitted: view.getUint32(20, true),
    ssid: text(data.subarray(24, 57)), detail: text(data.subarray(57))};
}
export class EthernetSession {
  constructor(link) {
    this.link = link; this.ticket = 0; this.retired = !link.connected; this.busy = false;
    this.lost = () => { this.retired = true; };
    link.addEventListener('disconnected', this.lost);
  }
  async perform(work) {
    if (this.retired || !this.link.connected) throw new Error('Reconnect to Highboy before continuing.');
    if (this.busy) throw new Error('An Ethernet request is still pending.');
    this.busy = true;
    try { return await work(); } finally { this.busy = false; }
  }
  async command(op, payload = new Uint8Array()) {
    const reply = await this.link.command(CATEGORY, op, payload);
    if (this.retired || !this.link.connected) throw new Error('Ethernet connection ended. Reconnect to Highboy.');
    return reply;
  }
  async start() {
    return this.perform(async () => {
      if (this.ticket) throw new Error('Stop the current Ethernet session first.');
      const reply = await this.command(START);
      if (!(reply instanceof Uint8Array) || reply.length !== 4 || !reply.some(Boolean)) {
        this.retired = true;
        await this.link.close(new Error('Invalid Ethernet start reply. Reconnect to Highboy.'));
        throw new Error('Invalid Ethernet start reply. Reconnect to Highboy.');
      }
      this.ticket = new DataView(reply.buffer, reply.byteOffset, 4).getUint32(0, true);
      return this.ticket;
    });
  }
  payload() {
    if (!this.ticket) throw new Error('Start Ethernet sharing first.');
    const data = new Uint8Array(4); new DataView(data.buffer).setUint32(0, this.ticket, true);
    return data;
  }
  async status() {
    return this.perform(async () => parseEthernetStatus(await this.command(STATUS, this.payload()), this.ticket));
  }
  async stop() { return this.perform(() => this.command(STOP, this.payload())); }
  dispose() { this.retired = true; this.link.removeEventListener('disconnected', this.lost); }
}
