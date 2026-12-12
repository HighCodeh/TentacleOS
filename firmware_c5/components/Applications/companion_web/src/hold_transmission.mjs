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


export class HoldTransmission {
 constructor(start,stop){this.start=start;this.stop=stop;this.held=false;this.pending=false;this.resolveRelease=null;}
 release(){this.held=false;this.resolveRelease?.();}
 async press(){
  if(this.pending)return;
  this.pending=true;this.held=true;
  const released=new Promise(resolve=>{this.resolveRelease=resolve;});
  try{await this.start(()=>this.held);await released;}
  finally{
   this.held=false;this.resolveRelease=null;
   try{await this.stop();}finally{this.pending=false;}
  }
 }
}
