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

import {GattSession,gattTarget,gattStates} from './gatt.mjs';
const POLL_MS=500;
const LEASE_MS=65000;
const hex=value=>value.toString(16).padStart(4,'0');
export async function showGatt(link,scan) {
  const session=new GattSession(link,gattTarget(scan));
  const dialog=document.createElement('dialog');dialog.className='editor-dialog gatt-dialog';
  dialog.innerHTML='<h2>GATT explorer</h2><p class="muted">Services and readable characteristics · connection limited to 60 seconds</p><p role="status"></p><div class="gatt-records"></div><pre class="gatt-value" hidden></pre><div class="dialog-actions"><button>Disconnect / close</button></div>';
  const status=dialog.querySelector('[role="status"]'),list=dialog.querySelector('.gatt-records'),value=dialog.querySelector('pre'),close=dialog.querySelector('button');
  let isClosing=false,isReading=false,disposed=false,timer,finish,deadline=Date.now()+LEASE_MS;
  const done=new Promise(resolve=>finish=resolve),services=new Map(),reads=[];
  let nextRecord=0,readGeneration=0,isReadAccepted=false,readHandle=0;
  const setError=error=>{status.textContent=error.message;status.classList.add('error');};
  const stop=async()=>{
    if(isClosing)return;isClosing=true;clearTimeout(timer);close.disabled=true;
    status.textContent='Disconnecting…';
    try{if(link.connected)await session.close();dialog.close();}
    catch(error){if(!disposed){setError(error);isClosing=false;close.disabled=false;close.textContent='Retry disconnect';}}
  };
  const lost=()=>{isClosing=true;clearTimeout(timer);dialog.close();};
  dialog.addEventListener('cancel',event=>{event.preventDefault();void stop();});
  dialog.addEventListener('close',()=>{disposed=true;isClosing=true;clearTimeout(timer);link.removeEventListener('disconnected',lost);dialog.remove();finish();},{once:true});
  close.onclick=()=>void stop();link.addEventListener('disconnected',lost);
  document.body.append(dialog);dialog.showModal();
  const addRecord=record=>{
    if(record.kind===1){
      const section=document.createElement('section');section.className='panel';
      const title=document.createElement('h3'),range=document.createElement('small');title.textContent=record.uuid;
      range.textContent=`Service · 0x${hex(record.start)}–0x${hex(record.end)}`;section.append(title,range);list.append(section);services.set(record.start,section);
    }else{
      const row=document.createElement('div');row.className='gatt-characteristic';
      const text=document.createElement('div'),name=document.createElement('strong'),meta=document.createElement('small');name.textContent=record.uuid;
      meta.textContent=`Handle 0x${hex(record.handle)} · ${[[2,'Read'],[4,'Write without response'],[8,'Write'],[16,'Notify'],[32,'Indicate']].filter(([bit])=>record.properties&bit).map(([,name])=>name).join(' / ')||'No supported properties'}`;
      text.append(name,meta);row.append(text);
      if(record.readable){const button=document.createElement('button');button.textContent='Read';reads.push(button);row.append(button);
        button.onclick=async()=>{if(isReading||isClosing)return;isReading=true;isReadAccepted=false;readHandle=record.handle;readGeneration++;for(const item of reads)item.disabled=true;status.classList.remove('error');value.hidden=true;
          try{await session.read(record.handle);if(isClosing)return;isReadAccepted=true;status.textContent=`Reading 0x${hex(record.handle)}…`;}
          catch(error){isReading=false;if(!isClosing)setError(error);}
        };
      }
      (services.get(record.start)||list).append(row);
    }
  };
  const poll=async()=>{
    if(isClosing)return;
    try{
      const generation=readGeneration;const snapshot=await session.status();if(isClosing)return;
      status.classList.remove('error');status.textContent=`${gattStates[snapshot.state]} · ${snapshot.count} records${snapshot.truncated?' · device cache limit reached':''}`;
      if(snapshot.error){status.classList.add('error');status.textContent+=` · ATT / stack error 0x${hex(snapshot.error)}`;}
      if(snapshot.state===3){
        if(isReading&&isReadAccepted&&generation===readGeneration){if(snapshot.handle!==readHandle)throw new Error('GATT read handle changed. Disconnect and reopen before reading again.');isReading=false;value.hidden=false;value.textContent=`0x${hex(snapshot.handle)} · ${snapshot.value.length} bytes${snapshot.error?' (read error; may be a partial value)':''}\n${[...snapshot.value].map(byte=>byte.toString(16).padStart(2,'0')).join(' ')||'(empty)'}`;}
        // One bounded record per iteration keeps Close responsive.
        if(nextRecord<snapshot.count){const record=await session.record(nextRecord);if(!isClosing){addRecord(record);nextRecord++;}}
      }
      for(const button of reads)button.disabled=snapshot.state!==3||isReading;
      if(snapshot.state===0||snapshot.state===6){close.textContent='Close';return;}
      if(Date.now()>deadline)throw new Error('GATT connection expired. Disconnect and reopen to try again.');
      timer=setTimeout(()=>void poll(),nextRecord<snapshot.count&&snapshot.state===3?20:POLL_MS);
    }catch(error){if(!isClosing){for(const button of reads)button.disabled=true;setError(error);}}
  };
  try{status.textContent='Connecting…';await session.start();if(!isClosing)void poll();}
  catch(error){if(!isClosing)setError(error);}
  await done;
}
