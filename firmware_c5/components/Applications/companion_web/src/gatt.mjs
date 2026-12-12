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

const CATEGORY = 2;
const RECORD_LIMIT = 48;
const VALUE_LIMIT = 64;
export const gattStates = ['Idle','Connecting','Discovering','Ready','Reading','Stopping','Error'];
export function parseGattStatus(data) {
  if (!(data instanceof Uint8Array) || data.length !== 72 || data[0] >= gattStates.length ||
      data[1] > RECORD_LIMIT || data[2] > 1 || data[7] > VALUE_LIMIT)
    throw new Error('Invalid GATT status.');
  const view = new DataView(data.buffer,data.byteOffset,data.byteLength);
  return {state:data[0],count:data[1],truncated:!!data[2],error:view.getUint16(3,true),
    handle:view.getUint16(5,true),value:data.slice(8,8+data[7])};
}
export function parseGattRecord(data) {
  if (!(data instanceof Uint8Array) || data.length !== 25 || ![1,2].includes(data[0]) ||
      ![16,32,128].includes(data[1])) throw new Error('Invalid GATT record.');
  const view = new DataView(data.buffer,data.byteOffset,data.byteLength);
  const start = view.getUint16(3,true), end = view.getUint16(5,true), handle = view.getUint16(7,true);
  if (!start || end < start || (data[0] === 2 && (handle < start || handle > end)))
    throw new Error('Invalid GATT handles.');
  const hex = [...data.slice(9,9+data[1]/8)].reverse().map(byte=>byte.toString(16).padStart(2,'0')).join('');
  const uuid = data[1] === 128 ? `${hex.slice(0,8)}-${hex.slice(8,12)}-${hex.slice(12,16)}-${hex.slice(16,20)}-${hex.slice(20)}` : `0x${hex}`;
  return {kind:data[0],properties:data[2],start,end,handle,uuid,readable:data[0] === 2 && !!(data[2]&2)};
}
export function gattTarget(scan) {
  if (!(scan instanceof Uint8Array) || scan.length !== 172 || scan[166] > 3)
    throw new Error('Invalid Bluetooth device address.');
  return scan.slice(160,167);
}

// Commands stay ordered even when Close arrives before discovery is acknowledged.
export class GattSession {
  constructor(link,target) {
    if (!(target instanceof Uint8Array) || target.length !== 7 || target[6] > 3)
      throw new Error('Invalid GATT target.');
    this.link=link;this.target=target.slice();this.queue=Promise.resolve();this.closed=false;
    this.started=false;this.stopRequired=false;this.records=new Map();this.retired=false;
    this.onDisconnect=()=>{this.retired=true;link.removeEventListener?.('disconnected',this.onDisconnect);};
    link.addEventListener?.('disconnected',this.onDisconnect);
  }
  async command(op,payload) {
    if(this.retired||this.link.connected===false)throw Error('GATT connection ended.');
    const response=await this.link.command(CATEGORY,op,payload);
    if(this.retired||this.link.connected===false)throw Error('GATT connection ended.');
    return response;
  }
  enqueue(work) {
    const pending=this.queue.then(work);
    this.queue=pending.catch(()=>{});
    return pending;
  }
  start() {
    return this.enqueue(async()=>{
      if(this.closed) return;
      if(this.started) throw new Error('GATT session already started.');
      // A lost acknowledgement must still be followed by a stop request.
      this.stopRequired=true;
      await this.command(0x66,this.target);
      this.started=true;
    });
  }
  status() {
    return this.enqueue(async()=>{
      if(this.closed || !this.started) throw new Error('GATT session is closed.');
      return parseGattStatus(await this.command(0x76));
    });
  }
  record(index) {
    return this.enqueue(async()=>{
      if(this.closed || !this.started) throw new Error('GATT session is closed.');
      if(!Number.isInteger(index) || index<0 || index>=RECORD_LIMIT) throw new Error('Invalid GATT record index.');
      const record=parseGattRecord(await this.command(0x77,Uint8Array.of(index)));
      if(record.readable)this.records.set(record.handle,record);
      return record;
    });
  }
  read(handle) {
    return this.enqueue(async()=>{
      if(this.closed || !this.started) throw new Error('GATT session is closed.');
      if(!this.records.has(handle)) throw new Error('Choose a discovered readable characteristic.');
      await this.command(0x78,Uint8Array.of(handle&255,handle>>8));
    });
  }
  close() {
    this.closed=true;
    return this.enqueue(async()=>{
      if(this.stopRequired&&!this.retired&&this.link.connected!==false){
        try{await this.command(0x79);}
        catch(error){if(!this.retired&&this.link.connected!==false)throw error;}
      }
      this.retired=true;this.link.removeEventListener?.('disconnected',this.onDisconnect);
      this.stopRequired=false;this.started=false;this.records.clear();
    });
  }
}
