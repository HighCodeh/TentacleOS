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


const GET=0x70,SET=0x71,STATUS=0x72,CANCEL=0x73;
export const wallpaperExtensions=['.png','.jpg','.jpeg','.gif','.hwp'];
export function encodeWallpaper({kind,fit,dim,motion,path=''}){
 const bytes=new TextEncoder().encode(path);
 if(![0,1,2].includes(kind)||![0,1].includes(fit)||!Number.isInteger(dim)||dim<0||dim>80||typeof motion!=='boolean'||bytes.length>255||bytes.includes(0)||
 (kind!==2?path!=='':!/^\/sdcard\/wallpapers\/[^/\\]+$/.test(path)||path.includes('..')||!wallpaperExtensions.some(ext=>path.toLowerCase().endsWith(ext))))throw new Error('Invalid wallpaper settings or file path.');
 const data=new Uint8Array(6+bytes.length);data.set([kind,fit,dim,Number(motion),bytes.length&255,bytes.length>>8]);data.set(bytes,6);return data;
}
export function parseWallpaper(data){
 if(data.length<6||data[3]>1||data.length!==6+data[4]+256*data[5])throw new Error('Invalid wallpaper response.');
 const config={kind:data[0],fit:data[1],dim:data[2],motion:!!data[3],path:new TextDecoder('utf-8',{fatal:true}).decode(data.subarray(6))};encodeWallpaper(config);return config;
}
export class WallpaperSession{
 constructor(link){this.link=link;this.pending=Promise.resolve();this.attempted=false;this.closing=false;this.ticket=null;this.retired=false;this.lost=()=>this.dispose();link.addEventListener('disconnected',this.lost);}
 guard(){if(this.retired||!this.link.connected)throw new Error('Wallpaper session disconnected. Reopen wallpaper settings.');}
 dispose(){this.retired=true;this.link.removeEventListener('disconnected',this.lost);}
 queue(work){const result=this.pending.then(async()=>{this.guard();const value=await work();this.guard();return value;});this.pending=result.catch(()=>{});return result;}
 get(){return this.queue(async()=>parseWallpaper(await this.link.command(0,GET)));}
 start(config){const data=encodeWallpaper(config);if(this.closing||this.attempted)throw new Error('Wallpaper validation already requested.');this.attempted=true;return this.queue(async()=>{const ticket=await this.link.command(0,SET,data);if(ticket.length!==4||!new DataView(ticket.buffer,ticket.byteOffset,4).getUint32(0,true))throw new Error('Invalid wallpaper ticket.');this.ticket=ticket;});}
 status(){if(!this.ticket)throw new Error('No wallpaper ticket.');return this.queue(async()=>{const data=await this.link.command(0,STATUS,this.ticket);if(data.length!==5||data[0]>1)throw new Error('Invalid wallpaper result.');return {pending:!!data[0],error:new DataView(data.buffer,data.byteOffset,5).getInt32(1,true)};});}
 async close({wait=ms=>new Promise(resolve=>setTimeout(resolve,ms))}={}){
  this.closing=true;await this.pending;this.guard();if(!this.attempted)return;
  for(let attempt=0;attempt<100;attempt++){const data=await this.queue(()=>this.link.command(0,CANCEL));if(data.length!==1||data[0]>1)throw new Error('Invalid wallpaper cleanup response.');if(!data[0]){this.attempted=false;return;}await wait(100);}
  throw new Error('Wallpaper is still stopping. Retry Close.');
 }
}
