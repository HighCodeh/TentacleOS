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


const TRACE_BYTES=40,TRACE_HOPS=8,TRACE_TIMEOUT_MS=15000,TRACE_POLL_MS=500;
export function parseTrace(data,target){
 if(data.length!==TRACE_BYTES||data[0]!==1||data[1]>1||data[2]>1||data[3]>TRACE_HOPS||data[1]+data[2]!==1||(!data[2]&&data[3]))throw Error('Invalid traceroute status.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
 if(view.getUint32(4,true)!==target)throw Error('Traceroute target changed.');
 return {pending:!!data[1],ready:!!data[2],hops:Array.from({length:data[3]},(_,i)=>view.getUint32(8+i*4,true))};
}
export class TraceSession{
 constructor(link,target){this.link=link;this.target=target;this.tail=Promise.resolve();this.started=false;this.closing=false;}
 queue(work){const reply=this.tail.then(work);this.tail=reply.catch(()=>{});return reply;}
 start(){
  if(this.started||this.closing||!Number.isInteger(this.target)||this.target<=0||this.target>=0xFFFFFFFF)return Promise.reject(Error('Invalid traceroute target or state.'));
  this.started=true;const data=new Uint8Array(4);new DataView(data.buffer).setUint32(0,this.target,true);
  return this.queue(async()=>parseTrace(await this.link.command(14,0x1D,data),this.target));
 }
 status(){if(!this.started||this.closing)return Promise.reject(Error('Traceroute is not active.'));return this.queue(async()=>parseTrace(await this.link.command(14,0x1E),this.target));}
 async close(){this.closing=true;await this.tail;if(!this.started)return;await this.queue(()=>this.link.command(14,0x1F));this.started=false;}
}
export async function showTraceroute(link,node){
 if(node.identity.length!==4)throw Error('Traceroute requires a Meshtastic node.');
 const target=new DataView(node.identity.buffer,node.identity.byteOffset,4).getUint32(0,false);
 const label=value=>'!'+value.toString(16).padStart(8,'0').toUpperCase();
 const session=new TraceSession(link,target),dialog=document.createElement('dialog');dialog.className='editor-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Meshtastic traceroute</h2><p data-target class="muted"></p></div></div><p class="notice">Discover the reported route to this node. A queued request does not guarantee a radio reply.</p><ol data-route class="capture-list"></ol><p data-status role="status">Ready to trace. Maximum wait: 15 seconds.</p><div class="dialog-actions"><button data-start class="primary">Trace route</button><button data-close>Close</button></div>';
 const $=s=>dialog.querySelector(s),status=$('[data-status]');$('[data-target]').textContent=(node.name||'Meshtastic node')+' · '+label(target);
 let disposed=false,closing=false,timer=null,deadline=0,finish;
 const done=new Promise(resolve=>finish=resolve);
 const paint=value=>{const list=$('[data-route]');list.replaceChildren();for(const [index,hop] of value.hops.entries()){const row=document.createElement('li');row.className='node-entry';row.textContent=`${index+1}. ${label(hop)}`;list.append(row);}status.textContent=value.ready?(value.hops.length?'Route received.':'Reply received with no reported hops.'):'Waiting for the node…';};
 const clear=()=>{if(timer!==null)clearTimeout(timer);timer=null;};
 const fail=error=>{status.textContent=error.message;status.classList.add('error');};
 const poll=async()=>{timer=null;if(disposed||closing)return;try{const value=await session.status();if(disposed||closing)return;paint(value);if(value.pending){if(Date.now()>=deadline){await session.close();if(!disposed&&!closing)status.textContent='No response within 15 seconds.';}else timer=setTimeout(poll,TRACE_POLL_MS);}}catch(error){if(!disposed&&!closing)fail(error);}};
 $('[data-start]').onclick=async()=>{if(session.started||closing||disposed)return;$('[data-start]').disabled=true;deadline=Date.now()+TRACE_TIMEOUT_MS;status.textContent='Queuing traceroute…';try{const value=await session.start();if(disposed||closing)return;paint(value);if(value.pending)timer=setTimeout(poll,TRACE_POLL_MS);}catch(error){if(!disposed&&!closing)fail(error);}};
 const close=async()=>{if(disposed||closing)return;closing=true;clear();$('[data-close]').disabled=true;try{if(link.connected)await session.close();if(!disposed)dialog.close();}catch(error){if(!disposed)fail(error);}finally{closing=false;if(!disposed)$('[data-close]').disabled=false;}};
 $('[data-close]').onclick=close;dialog.addEventListener('cancel',event=>{event.preventDefault();void close();});
 const disconnected=()=>dialog.close();link.addEventListener('disconnected',disconnected);
 dialog.addEventListener('close',()=>{disposed=true;clear();link.removeEventListener('disconnected',disconnected);dialog.remove();finish();},{once:true});
 document.body.append(dialog);dialog.showModal();await done;
}
