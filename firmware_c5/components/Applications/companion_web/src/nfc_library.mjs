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

import {showNFCDelete} from './nfc_delete.mjs';

import {showNfcProtocol} from './nfc_protocol_dialog.mjs';
import {pickCompatibleNFC} from './nfc_catalog_dialog.mjs';

const RECORD_BYTES=50,MAX_CARDS=16;
const protocols=['ISO14443-3A','ISO14443-3B','ISO14443-4A','ISO14443-4B','FeliCa','ISO15693','MIFARE Classic','MIFARE Ultralight','MIFARE Plus','MIFARE DESFire','ST25TB','SLIX','Texkom'];
const hex=bytes=>Array.from(bytes,value=>value.toString(16).padStart(2,'0').toUpperCase()).join(' ');
export function parseNFCLibrary(data){
 if(!(data instanceof Uint8Array)||data.length<2||data[0]!==1||data[1]>MAX_CARDS||data.length!==2+data[1]*RECORD_BYTES)throw Error('Invalid NFC library response.');
 return Array.from({length:data[1]},(_,index)=>{
  const row=data.subarray(2+index*RECORD_BYTES,2+(index+1)*RECORD_BYTES),end=row.subarray(1,33).indexOf(0),length=row[34],payload=new DataView(row.buffer,row.byteOffset,row.byteLength).getUint16(48,true);
  if(row[0]!==index||end<0||length<1||length>10||payload>2048)throw Error('Invalid NFC card metadata.');
  const name=new TextDecoder('utf-8',{fatal:true}).decode(row.subarray(1,1+end));
  return {index,name,record:row.slice(),protocol:protocols[row[33]]??`Unknown (${row[33]})`,uid:hex(row.subarray(35,35+length)),atqa:hex(row.subarray(45,47)),sak:hex(row.subarray(47,48)),payload};
 });
}
export async function showNFCLibrary(link){
 const dialog=document.createElement('dialog');dialog.className='editor-dialog nfc-library-dialog';
 dialog.innerHTML='<div class="panel-head"><div><h2>Saved NFC cards</h2><p class="muted">Native Highboy library · persistent storage</p></div></div><p class="notice">Select a card to inspect its saved identity. Load for emulation finds compatible SD profiles when the saved identity needs a full capture.</p><div class="nfc-library-layout"><div data-cards class="nfc-library-cards" aria-label="Saved cards"></div><section class="nfc-library-detail"><h3 data-selected>Card details</h3><p data-hint class="muted">Choose a saved card to see its identity and stored data.</p><dl data-details class="details"></dl><button data-emulate hidden>Load for emulation…</button><button data-delete hidden>Delete selected card…</button></section></div><p data-status role="status"></p><div class="dialog-actions"><button data-refresh>Refresh library</button><button data-close>Close</button></div>';
 const $=selector=>dialog.querySelector(selector);let closed=false,loading=false,selected=null,finish;const done=new Promise(resolve=>finish=resolve);
 const close=()=>{if(!closed)dialog.close();};
 link.addEventListener?.('disconnected',close);
 dialog.addEventListener('close',()=>{closed=true;link.removeEventListener?.('disconnected',close);dialog.remove();if(!loading)finish();},{once:true});
 $('[data-close]').onclick=close;
 const load=async()=>{
  if(loading||closed)return;loading=true;$('[data-refresh]').disabled=true;$('[data-status]').textContent='Reading saved cards…';$('[data-cards]').replaceChildren();$('[data-details]').replaceChildren();selected=null;$('[data-emulate]').hidden=true;$('[data-delete]').hidden=true;$('[data-selected]').textContent='Card details';$('[data-hint]').hidden=false;
  try{
   const cards=parseNFCLibrary(await link.command(0x12,0x10));if(closed)return;
   for(const card of cards){const button=document.createElement('button');button.className='nfc-library-card';button.setAttribute('aria-pressed','false');
    const name=document.createElement('strong'),protocol=document.createElement('span'),uid=document.createElement('code');name.textContent=card.name||'Unnamed card';protocol.textContent=card.protocol;uid.textContent=card.uid;button.append(name,protocol,uid);button.title=card.protocol+' · '+card.uid;
    button.onclick=()=>{if(closed||loading)return;selected=card;$('[data-emulate]').hidden=![5,6,7,8,11,12].includes(card.record[33]);for(const row of $('[data-cards]').children)row.setAttribute('aria-pressed',String(row===button));$('[data-selected]').textContent=card.name||'Unnamed card';$('[data-hint]').hidden=true;$('[data-delete]').hidden=false;$('[data-details]').replaceChildren();for(const [name,value] of [['Name',card.name||'Unnamed card'],['Protocol',card.protocol],['UID',card.uid],['ATQA (saved)',card.atqa],['SAK (saved)',card.sak],['Stored payload',card.payload+' bytes']]){const row=document.createElement('div'),dt=document.createElement('dt'),dd=document.createElement('dd');dt.textContent=name;dd.textContent=value;row.append(dt,dd);$('[data-details]').append(row);}};
    $('[data-cards]').append(button);
   }
   $('[data-status]').textContent=cards.length?`${cards.length} / ${MAX_CARDS} cards · Select a card`:'No cards saved on Highboy.';
  }catch(error){if(!closed)$('[data-status]').textContent='Library unavailable: '+error.message;}
  finally{loading=false;if(closed)finish();else $('[data-refresh]').disabled=false;}
 };
 $('[data-emulate]').onclick=async()=>{
  if(closed||loading||!selected||![5,6,7,8,11,12].includes(selected.record[33]))return;
  loading=true;$('[data-refresh]').disabled=true;$('[data-emulate]').disabled=true;
  try{if([6,7,8].includes(selected.record[33])){const profile=await pickCompatibleNFC(link,selected);if(profile&&!closed)await showNfcProtocol(link,true,null,false,profile);}else await showNfcProtocol(link,false,selected);}
  finally{loading=false;if(closed)finish();else{$('[data-emulate]').disabled=false;await load();}}
 };
 $('[data-delete]').onclick=async()=>{
  if(closed||loading||!selected)return;
  loading=true;$('[data-refresh]').disabled=true;$('[data-delete]').disabled=true;
  try{await showNFCDelete(link,selected);}
  finally{loading=false;if(closed)finish();else{$('[data-delete]').disabled=false;await load();}}
 };
 $('[data-refresh]').onclick=load;document.body.append(dialog);dialog.showModal();void load();await done;
}
