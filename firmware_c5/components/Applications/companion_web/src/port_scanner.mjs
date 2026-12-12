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


const CATEGORY=1,START=0x70,STOP=0x71,STATUS=0x72,RESULTS=0x73;
export const portScanStates=['Idle','Scanning','Stopping','Completed','Cancelled','Failed'];
export function portScanFeedback(snapshot){
 const hasResults=snapshot.stored>0||snapshot.saved>0;
 if(snapshot.error){
  const hint=snapshot.error===0x103?' Check the Highboy Wi-Fi uplink and whether another operation is using the scanner.':'';
  return `Scan failed (0x${(snapshot.error>>>0).toString(16)}).${hint} ${hasResults?'Earlier results remain available.':'No results were collected.'}`;
 }
 if(snapshot.busy)return 'Scanning. Stop preserves results collected so far.';
 if(snapshot.state===4)return hasResults?'Cancelled. Partial results remain available.':'Cancelled before any results were collected.';
 return hasResults?'Results available. Configure another scan or close.':'No port results collected. Configure another scan or close.';
}
function text(data){const end=data.indexOf(0);if(end<0)throw new Error('Unterminated scanner text.');return new TextDecoder().decode(data.subarray(0,end));}
export function encodePortScan(config){
 const {targetMode,portMode,protocol,ping,target='',ports=''}=config;
 if(!Number.isInteger(targetMode)||targetMode<0||targetMode>4||!Number.isInteger(portMode)||portMode<0||portMode>2||!Number.isInteger(protocol)||protocol<0||protocol>2||typeof ping!=='boolean')throw new Error('Invalid scanner options.');
 const address=new TextEncoder().encode(target),list=new TextEncoder().encode(ports);
 if(address.length>47||list.length>191||address.includes(0)||list.includes(0))throw new Error('Scanner address or port list is too long.');
 const data=new Uint8Array(6+address.length+list.length);data.set([targetMode,portMode,protocol,Number(ping),address.length,list.length]);data.set(address,6);data.set(list,6+address.length);return data;
}
export function parsePortScanStatus(data){
 if(data.length!==171||data[0]!==1||data[1]>5||data[2]>31||data[3]>1||data[4]>8)throw new Error('Invalid scanner status.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),stored=view.getUint16(5,true);if(stored>128)throw new Error('Invalid result count.');
 const result={state:data[1],busy:!!(data[2]&1),probing:!!(data[2]&2),ping:!!(data[2]&4),discovered:!!(data[2]&8),owned:!!(data[2]&16),protocol:data[3],probeCount:data[4],stored,error:view.getInt32(7,true),storageError:view.getInt32(11,true),ip:text(data.subarray(59,75)),archive:text(data.subarray(75,171))};
 ['hostsProbed','hostsDone','hostsTotal','hostsSkipped','hostsResponded','portsDone','portsTotal','found','uncertain','filtered','saved'].forEach((name,index)=>result[name]=view.getUint32(15+index*4,true));return result;
}
export function parsePortScanResults(data,offset){
 if(data.length<5||data[4]>4||data.length!==5+data[4]*84)throw new Error('Invalid scanner page.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),total=view.getUint16(0,true);
 if(total>128||view.getUint16(2,true)!==offset||offset<0||offset>128||data[4]&&offset+data[4]>total)throw new Error('Invalid scanner cursor.');
 const rows=[];for(let index=0;index<data[4];index++){const start=5+index*84,port=view.getUint16(start+16,true),protocol=data[start+18],state=data[start+19];if(!port||protocol>1||state>2)throw new Error('Invalid port result.');rows.push({ip:text(data.subarray(start,start+16)),port,protocol,state,banner:text(data.subarray(start+20,start+84))});}return {total,offset,rows};
}
export class PortScanSession{
 constructor(link){this.link=link;this.pending=Promise.resolve();this.started=false;this.closing=false;}
 queue(work){const result=this.pending.then(work);this.pending=result.catch(()=>{});return result;}
 start(config){if(this.closing||this.started)return Promise.reject(new Error('Scanner session is already active.'));const data=encodePortScan(config);this.started=true;return this.queue(()=>this.link.command(CATEGORY,START,data));}
 status(){return this.queue(async()=>parsePortScanStatus(await this.link.command(CATEGORY,STATUS)));}
 results(offset){if(!Number.isInteger(offset)||offset<0||offset>128)return Promise.reject(new Error('Invalid scanner cursor.'));return this.queue(async()=>parsePortScanResults(await this.link.command(CATEGORY,RESULTS,Uint8Array.of(offset&255,offset>>8)),offset));}
 async stop({wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
  this.closing=true;await this.pending;if(!this.started)return;
  await this.queue(()=>this.link.command(CATEGORY,STOP));
  for(let attempt=0;attempt<25;attempt++){const snapshot=await this.status();if(!snapshot.busy||!snapshot.owned){this.started=false;return;}await wait(200);}
  throw new Error('Scanner is still stopping. Retry Stop; partial results remain on Highboy.');
 }
}
