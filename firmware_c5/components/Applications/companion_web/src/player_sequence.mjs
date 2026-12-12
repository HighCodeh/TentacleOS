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

export class PlayerSequence {
 constructor(){this.cancel();}
 cancel(){this.epoch=(this.epoch||0)+1;this.file=null;this.tracks=[];}
 arm(file,tracks=[]){this.cancel();this.file={...file};this.tracks=tracks.map(track=>({...track}));}
 ended(active,error){
  if(error){this.cancel();return null;}
  if(active||!this.file)return null;
  const result={file:this.file,tracks:this.tracks,epoch:this.epoch};this.file=null;
  return result;
 }
 current(epoch){return this.epoch===epoch;}
}
