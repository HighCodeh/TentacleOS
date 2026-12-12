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

export function createInteractiveAction({background, busy, run, notify}) {
 let waiting=false;
 return async (work, success, current=()=>true) => {
  if(waiting)return;
  const pending=background();
  if(busy()&&pending){
   waiting=true;
   try{await pending;}finally{waiting=false;}
   if(!current())return;
  }
  if(!current())return;
  if(busy()){notify('Highboy is finishing another request. Please try again in a moment.');return;}
  return run(work,success);
 };
}
