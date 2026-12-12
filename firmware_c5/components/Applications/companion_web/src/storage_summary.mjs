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

import {parseStorageInfo} from './storage_info.mjs';

export class StorageSummary {
 constructor(link,changed){this.link=link;this.changed=changed;this.generation=0;this.reset();}
 reset(){this.generation++;this.value={label:'Not checked',detail:'Waiting for a card query',percent:null};this.changed?.();}
 async refresh(){
  const generation=this.generation;
  try{
   const info=parseStorageInfo(await this.link.command(0,0x74));
   if(generation!==this.generation||!this.link.connected)return;
   if(!info.mounted)this.value={label:'Not mounted',detail:'microSD is unavailable',percent:null};
   else if(info.error)this.value={label:'Capacity unavailable',detail:'Card mounted · query failed (0x'+(info.error>>>0).toString(16)+')',percent:null};
   else {
    const percent=100*info.used/info.total;
    const gib=bytes=>(bytes/1024**3).toFixed(2);
    this.value={label:percent.toFixed(1)+'% used',detail:gib(info.used)+' / '+gib(info.total)+' GiB · '+(info.filesystem||'Mounted'),percent};
   }
  }catch(error){
   if(generation!==this.generation||!this.link.connected)return;
   this.value={label:'Storage unavailable',detail:error.message||'Storage query failed',percent:null};
  }
  this.changed?.();
 }
}
