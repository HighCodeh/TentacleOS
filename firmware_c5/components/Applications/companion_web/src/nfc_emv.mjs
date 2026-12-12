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


const NFC=0x12,START=0x38,STATUS=0x39,STOP=0x3a,CARD=0x3b;
const STATUS_BYTES=32,CARD_HEADER=84,CARD_MAX=1148,FIELD_COUNT=14,FIELD_MAX=27,LOG_COUNT=16,LOG_FIELDS=6,LOG_FIELD_MAX=6,APP_COUNT=8;
export const emvStages=['Idle','Initializing','Searching for card','Activating ISO-DEP','Selecting PPSE','Reading applications','Complete'];
export const emvFields=['PAN','AIP','Application name','Application label','Cardholder','Expiry (YYMMDD)','Effective date (YYMMDD)','Country','Currency','PIN tries remaining','ATC','Last online ATC','Priority','Log entry'];
export const emvLogFields=['ATC','Amount (BCD)','Country','Currency','Date (YYMMDD)','Time (HHMMSS)'];
function viewOf(bytes){if(!(bytes instanceof Uint8Array))throw Error('Invalid EMV response.');return new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);}
export function parseEmvStatus(bytes,ticket=null){
 const view=viewOf(bytes);
 if(bytes.length!==STATUS_BYTES||bytes[4]>1||bytes[5]>1||bytes[6]>=emvStages.length||bytes[7]>=emvStages.length||bytes[14]>APP_COUNT||bytes[15]>10||bytes.subarray(26).some(value=>value!==0)||(ticket!==null&&view.getUint32(0,true)!==ticket))throw Error('Invalid or stale EMV status.');
 return {ticket:view.getUint32(0,true),active:!!bytes[4],cancelled:!!bytes[5],stage:bytes[6],failedStage:bytes[7],error:view.getInt32(8,true),sw:view.getUint16(12,true),count:bytes[14],uid:bytes.slice(16,16+bytes[15])};
}
export function parseEmvCard(bytes,ticket,index){
 const view=viewOf(bytes);
 if(bytes.length<CARD_HEADER||bytes.length>CARD_MAX||view.getUint32(0,true)!==ticket||bytes[4]!==index||index>=APP_COUNT||bytes[5]>1||bytes[6]>16||bytes[7]>LOG_COUNT)throw Error('Invalid or stale EMV application.');
 const text=(offset,length)=>{const part=bytes.subarray(offset,offset+length),end=part.indexOf(0);if(end<0)throw Error('Unterminated EMV text.');return new TextDecoder().decode(part.subarray(0,end));};
 const result={index,complete:!!bytes[5],error:view.getInt32(8,true),sw:view.getUint16(12,true),records:view.getUint16(14,true),priority:bytes[16],label:text(17,17),aid:bytes.slice(34,34+bytes[6]),saved:text(50,32),pdolSize:view.getUint16(82,true),fields:[],logs:[]};
 let offset=CARD_HEADER;
 const field=max=>{if(offset>=bytes.length)throw Error('Truncated EMV field.');const length=bytes[offset++];if(length>max||offset+length>bytes.length)throw Error('Invalid EMV field length.');const value=bytes.slice(offset,offset+length);offset+=length;return value;};
 for(let i=0;i<FIELD_COUNT;i++)result.fields.push(field(FIELD_MAX));
 for(let row=0;row<bytes[7];row++){const log=[];for(let i=0;i<LOG_FIELDS;i++)log.push(field(LOG_FIELD_MAX));result.logs.push(log);}
 if(offset!==bytes.length)throw Error('Unexpected EMV trailing data.');
 return result;
}
export class EmvSession{
 constructor(link){this.link=link;this.ticket=0;this.used=false;this.closing=false;this.resultCount=0;this.tail=Promise.resolve();this.retired=false;this.lost=()=>{this.retired=true;};link.addEventListener?.('disconnected',this.lost);}
 dispose(){this.retired=true;this.link.removeEventListener?.('disconnected',this.lost);}
 async command(op,payload){
  if(this.retired||this.link.connected===false)throw Error('EMV connection ended. Reopen after reconnecting.');
  const result=await this.link.command(NFC,op,payload);
  if(this.retired||this.link.connected===false)throw Error('EMV connection ended. Reopen after reconnecting.');
  return result;
 }
 queue(work){const result=this.tail.then(work);this.tail=result.catch(()=>{});return result;}
 payload(extra=0){const bytes=new Uint8Array(4+extra);new DataView(bytes.buffer).setUint32(0,this.ticket,true);return bytes;}
 start(filename=null){
  if(this.used||this.closing)return Promise.reject(Error('EMV session already started.'));
  if(filename!==null&&(typeof filename!=='string'||!filename||/[\\/\r\n\0]/.test(filename)||filename.includes('..')))return Promise.reject(Error('Choose a saved EMV profile.'));
  const payload=filename===null?new Uint8Array():new TextEncoder().encode(filename);
  if(payload.length>109)return Promise.reject(Error('EMV filename is too long.'));
  this.used=true;
  return this.queue(async()=>{const bytes=await this.command(START,payload);if(!(bytes instanceof Uint8Array)||bytes.length!==4)throw Error('Invalid EMV acknowledgement. Stop to recover.');this.ticket=viewOf(bytes).getUint32(0,true);if(!this.ticket)throw Error('Missing EMV session. Stop to recover.');});
 }
 status(){if(!this.ticket||this.closing)return Promise.reject(Error('EMV status unavailable.'));return this.queue(async()=>parseEmvStatus(await this.command(STATUS,this.payload()),this.ticket));}
 card(index){if(!this.ticket||(this.closing&&(this.used||index>=this.resultCount))||!Number.isInteger(index)||index<0||index>=APP_COUNT)return Promise.reject(Error('Invalid EMV application index.'));return this.queue(async()=>{const payload=this.payload(1);payload[4]=index;return parseEmvCard(await this.command(CARD,payload),this.ticket,index);});}
 async stop(){this.closing=true;await this.tail;if(!this.used||this.retired||!this.link.connected)return null;return this.queue(async()=>{if(!this.link.connected)return null;const value=parseEmvStatus(await this.command(STOP,this.ticket?this.payload():new Uint8Array()),this.ticket||null);if(!value.active){this.used=false;this.resultCount=value.count;}return value;});}
}
