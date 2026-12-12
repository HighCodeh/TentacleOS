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


const OPEN=0x6b,TRANSFER=0x6c,CONTROL=0x6d,CLOSE=0x6e,STATUS=0x6f;
export function encodeSpiConfig({clock,cs,control,mode}){
 if(!Number.isInteger(clock)||clock<100000||clock>4000000||![7,9].includes(cs)||![7,9].includes(control)||cs===control||!Number.isInteger(mode)||mode<0||mode>3)throw new Error('Invalid SPI configuration.');
 const data=new Uint8Array(7);new DataView(data.buffer).setUint32(0,clock,true);data.set([cs,control,mode],4);return data;
}
export function parseSpiBytes(value){
 const tokens=value.trim().split(/\s+/);if(tokens.length>64||tokens.some(token=>! /^[0-9a-f]{2}$/i.test(token)))throw new Error('Enter 1–64 hexadecimal bytes, separated by spaces.');
 return Uint8Array.from(tokens,token=>parseInt(token,16));
}
export function parseSpiStatus(data){
 if(data.length!==9||data[0]!==1||![0,1,3].includes(data[1]))throw new Error('Invalid SPI status.');
 const result={owned:!!(data[1]&1),ready:!!(data[1]&2),cs:data[2],control:data[3],mode:data[4],clock:new DataView(data.buffer,data.byteOffset,data.byteLength).getUint32(5,true)};
 if(result.owned)encodeSpiConfig(result);else if(data.subarray(2).some(value=>value!==0))throw new Error('Invalid idle SPI status.');return result;
}
export class HeaderSpiSession{
 constructor(link){this.link=link;this.pending=Promise.resolve();this.opened=false;this.ready=false;this.closing=false;}
 queue(work){const result=this.pending.then(work);this.pending=result.catch(()=>{});return result;}
 status(){return this.queue(async()=>parseSpiStatus(await this.link.command(0,STATUS)));}
 open(config){const data=encodeSpiConfig(config);if(this.opened||this.closing)return Promise.reject(new Error('SPI session already requested.'));this.opened=true;return this.queue(async()=>{await this.link.command(0,OPEN,data);this.ready=true;});}
 transfer(data){if(this.closing||!this.ready||!(data instanceof Uint8Array)||data.length<1||data.length>64)return Promise.reject(new Error('SPI is not ready or transfer is invalid.'));const copy=data.slice();return this.queue(async()=>{const rx=await this.link.command(0,TRANSFER,copy);if(rx.length!==copy.length)throw new Error('Incomplete SPI response. Transaction was not retried.');return rx;});}
 control(high){if(this.closing||!this.ready||typeof high!=='boolean')return Promise.reject(new Error('SPI control is unavailable.'));return this.queue(()=>this.link.command(0,CONTROL,Uint8Array.of(Number(high))));}
 async close({wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){this.closing=true;await this.pending;this.ready=false;if(!this.opened)return;for(let attempt=0;attempt<25;attempt++){const data=await this.queue(()=>this.link.command(0,CLOSE));if(data.length!==1||data[0]>1)throw new Error('Invalid SPI cleanup response.');if(!data[0]){this.opened=false;return;}await wait(200);}throw new Error('SPI cleanup pending. Retry Close.');}
}
