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

import {MouseSession,MouseJiggle} from './mouse.mjs';
const STATES=['Mouse stopped','Waiting for HID connection / stopping','Mouse ready','A script is using HID'];
export async function showMouse(link,target,{keyboard=false}={}){
 const session=new MouseSession(link),dialog=document.createElement('dialog');dialog.className=keyboard?'editor-dialog keyboard-dialog':'editor-dialog';
 dialog.innerHTML='<h2>'+ (keyboard?'Bluetooth keyboard':'Remote mouse') +'</h2><p class="muted">'+(target===1?'Bluetooth HID':'USB HID')+' · Stops after 60 seconds without input</p><p role="status">Starting…</p><div class="mouse-controls"></div><div class="toolbar"><button class="mouse-jiggle" disabled>Start circular jiggle</button></div><p class="muted">Jiggle follows a 16-unit circle. Each move waits for acknowledgment, then 70 ms; slower links reduce its rate.</p><div class="dialog-actions"><button class="mouse-close">Stop / close</button></div>';
 const status=dialog.querySelector('[role="status"]'),controls=dialog.querySelector('.mouse-controls'),close=dialog.querySelector('.mouse-close');
 let closing=false,sending=false,ready=false,timer,finish,modifiers=0;
 const done=new Promise(resolve=>finish=resolve),buttons=[];
 const jiggleButton=dialog.querySelector('.mouse-jiggle');
 jiggleButton.hidden=keyboard;
 if(keyboard)jiggleButton.parentElement?.nextElementSibling?.remove();
 const jiggle=new MouseJiggle(session,{onError:err=>error(err)});
 const update=()=>{for(const button of buttons)button.disabled=!ready||closing||sending||jiggle.active;jiggleButton.disabled=!ready||closing||sending;jiggleButton.textContent=jiggle.active?'Stop jiggle':'Start circular jiggle';jiggleButton.setAttribute('aria-pressed',String(jiggle.active));};
 const error=err=>{jiggle.stop();status.textContent=err.message;status.classList.add('error');ready=false;update();};
 const send=async(action,x,y)=>{if(!ready||closing||sending||jiggle.active)return;sending=true;update();try{if(keyboard)await session.key(action,modifiers|x);else await session.input(action,x,y);}catch(err){error(err);}finally{sending=false;update();}};
 const groups=keyboard?[
  ['Letters',Array.from('abcdefghijklmnopqrstuvwxyz',(letter,index)=>[letter.toUpperCase(),index+4,0,0])],
  ['Numbers',Array.from('1234567890',(number,index)=>[number,index+0x1e,0,0])],
  ['Editing',[['Space',0x2c,0,0],['Enter',0x28,0,0],['Tab',0x2b,0,0],['Backspace',0x2a,0,0],['Escape',0x29,0,0],['Delete',0x4c,0,0],['GUI key',0,8,0]]],
  ['Navigation',[['←',0x50,0,0],['↑',0x52,0,0],['↓',0x51,0,0],['→',0x4f,0,0],['Home',0x4a,0,0],['End',0x4d,0,0]]],
  ['Symbols',[['.',0x37,0,0],[',',0x36,0,0],['-',0x2d,0,0],['_',0x2d,2,0],['/',0x38,0,0],[':',0x33,2,0],[';',0x33,0,0],['!',0x1e,2,0],['?',0x38,2,0]]]
 ]:[['Move',[['↖',1,-12,-12],['↑',1,0,-12],['↗',1,12,-12],['←',1,-12,0],['↓',1,0,12],['→',1,12,0]]],['Click',[['Left click',2,1,0],['Middle click',2,4,0],['Right click',2,2,0]]],['Scroll',[['Scroll up',3,1,0],['Scroll down',3,-1,0]]]];
 if(keyboard){
  const row=document.createElement('div');row.className='keyboard-modifiers';row.setAttribute('role','group');row.setAttribute('aria-label','Modifiers');
  for(const [label,bit] of [['Ctrl',1],['Shift',2],['Alt / Option',4],['GUI / Command',8]]){
   const button=document.createElement('button');button.textContent=label;button.setAttribute('aria-pressed','false');
   button.onclick=()=>{if(!ready||closing||sending)return;modifiers^=bit;button.setAttribute('aria-pressed',String(!!(modifiers&bit)));};buttons.push(button);row.append(button);
  }
  const hint=document.createElement('p');hint.className='muted';hint.textContent='US keyboard layout. Select modifiers, then a key. Every press includes release.';controls.append(hint,row);
 }
 for(const [title,items] of groups){
  const group=document.createElement('section'),heading=document.createElement('h3'),row=document.createElement('div');heading.textContent=title;row.className=keyboard?'keyboard-keys':'toolbar';row.setAttribute('role','group');row.setAttribute('aria-label',title);group.append(heading,row);controls.append(group);
  for(const [label,action,x,y] of items){const button=document.createElement('button');button.textContent=label;button.disabled=true;button.onclick=()=>void send(action,x,y);buttons.push(button);row.append(button);}
 }
 const stop=async()=>{
  if(closing)return;closing=true;jiggle.stop();clearTimeout(timer);close.disabled=true;update();status.textContent=keyboard?'Stopping keyboard…':'Stopping mouse…';
  try{if(link.connected)await session.close();dialog.close();}
  catch(err){error(err);closing=false;close.disabled=false;close.textContent='Retry close';}
 };
 jiggleButton.onclick=()=>{if(!ready||closing||sending)return;if(jiggle.active)jiggle.stop();else jiggle.start();update();};
 const lost=()=>{jiggle.stop();closing=true;clearTimeout(timer);dialog.close();};
 const hidden=()=>{if(document.hidden)void stop();};
 dialog.addEventListener('cancel',event=>{event.preventDefault();void stop();});
 dialog.addEventListener('close',()=>{jiggle.stop();clearTimeout(timer);link.removeEventListener('disconnected',lost);window.removeEventListener('blur',stop);document.removeEventListener('visibilitychange',hidden);dialog.remove();finish();},{once:true});
 close.onclick=()=>void stop();link.addEventListener('disconnected',lost);window.addEventListener('blur',stop);document.addEventListener('visibilitychange',hidden);
 document.body.append(dialog);dialog.showModal();
 const poll=async()=>{if(closing)return;try{const state=await session.status();if(closing)return;ready=state===2;if(!ready)jiggle.stop();status.textContent=keyboard?STATES[state].replaceAll('Mouse','Keyboard'):STATES[state];status.classList.remove('error');update();if(state!==0&&state!==3)timer=setTimeout(()=>void poll(),500);}catch(err){if(!closing)error(err);}};
 try{await session.start(target);if(!closing)void poll();}catch(err){if(!closing)error(err);}
 await done;
}

export const showKeyboard=(link)=>showMouse(link,1,{keyboard:true});
