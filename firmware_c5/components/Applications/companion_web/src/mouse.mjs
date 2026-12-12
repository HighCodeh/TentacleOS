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

const CATEGORY=12;
export function parseMouseState(data){
 if(data.length!==1||data[0]>3)throw new Error('Invalid mouse status.');return data[0];
}
export function mouseReport(action,x=0,y=0){
 if(![1,2,3].includes(action)||![x,y].every(value=>Number.isInteger(value)&&value>=-127&&value<=127)||
    (action!==1&&y!==0)||(action===2&&(x<1||x>7)))throw new Error('Invalid mouse input.');
 return Uint8Array.of(action,x&255,y&255,0);
}
export class MouseSession {
 constructor(link,{wait=ms=>new Promise(resolve=>setTimeout(resolve,ms)),now=()=>Date.now()}={}){
  this.link=link;this.wait=wait;this.now=now;this.queue=Promise.resolve();this.closed=false;this.attempted=false;this.inputPending=false;
 }
 enqueue(work){const pending=this.queue.then(work);this.queue=pending.catch(()=>{});return pending;}
 start(target){
  if(![0,1].includes(target))return Promise.reject(new Error('Invalid mouse output.'));
  return this.enqueue(async()=>{if(this.closed)return;if(this.attempted)throw new Error('Mouse already started.');this.attempted=true;await this.link.command(CATEGORY,0x14,Uint8Array.of(target));});
 }
 status(){return this.enqueue(async()=>parseMouseState(await this.link.command(CATEGORY,0x16)));}
 input(action,x=0,y=0){
  return this.submit(0x15,mouseReport(action,x,y));
 }
 key(keycode,modifiers=0){
  if(!Number.isInteger(keycode)||keycode<0||keycode>0x73||(keycode>0&&keycode<4)||!Number.isInteger(modifiers)||modifiers<0||modifiers>255)throw Error('Invalid keyboard input.');
  return this.submit(0x17,Uint8Array.of(keycode,modifiers));
 }
 submit(op,data){
  if(this.closed||!this.attempted)return Promise.reject(new Error('Mouse is closed.'));
  if(this.inputPending)return Promise.reject(new Error('Previous mouse input is still pending.'));
  this.inputPending=true;
  return this.enqueue(async()=>{if(!this.closed)await this.link.command(CATEGORY,op,data);}).finally(()=>{this.inputPending=false;});
 }
 close(){
  this.closed=true;
  return this.enqueue(async()=>{
   if(!this.attempted)return;
   let state=parseMouseState(await this.link.command(CATEGORY,0x16));
   if(state===0||state===3){this.attempted=false;return;}
   await this.link.command(CATEGORY,0x11);
   const deadline=this.now()+10000;
   do{
    state=parseMouseState(await this.link.command(CATEGORY,0x16));
    if(state===0||state===3){this.attempted=false;return;}
    if(this.now()>=deadline)throw new Error('Mouse is still stopping. Retry close.');
    await this.wait(100);
   }while(true);
  });
 }
}

const JIGGLE_INTERVAL_MS=70,JIGGLE_STEPS=20,JIGGLE_RADIUS=16;
export class MouseJiggle {
 constructor(session,{schedule=(callback,ms)=>setTimeout(callback,ms),cancel=id=>clearTimeout(id),onError=()=>{}}={}){
  this.session=session;this.schedule=schedule;this.cancel=cancel;this.onError=onError;this.active=false;this.generation=0;this.pending=Promise.resolve();this.timer=null;
 }
 start(){
  if(this.active)return;this.active=true;const generation=++this.generation;
  let step=0,x=0,y=JIGGLE_RADIUS;
  const tick=()=>{
   if(!this.active||generation!==this.generation)return;
   const angle=(++step%JIGGLE_STEPS)*2*Math.PI/JIGGLE_STEPS;
   const nextX=Math.round(JIGGLE_RADIUS*Math.sin(angle)),nextY=Math.round(JIGGLE_RADIUS*Math.cos(angle));
   this.pending=Promise.resolve().then(()=>{
    if(!this.active||generation!==this.generation)return;
    return this.session.input(1,nextX-x,nextY-y);
   }).then(()=>{
    if(!this.active||generation!==this.generation)return;
    x=nextX;y=nextY;this.timer=this.schedule(tick,JIGGLE_INTERVAL_MS);
   }).catch(error=>{if(generation===this.generation){this.stop();this.onError(error);}});
  };
  this.pending.then(tick);
 }
 stop(){this.active=false;++this.generation;this.cancel(this.timer);this.timer=null;}
}
