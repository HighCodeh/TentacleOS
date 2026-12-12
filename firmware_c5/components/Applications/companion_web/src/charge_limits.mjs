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

export function parseChargeLimits(data){
 if(data.length<4||data.length>32||data.length%2)throw new Error('Invalid charge limit options.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),selected=view.getUint16(0,true),options=[];
 for(let offset=2;offset<data.length;offset+=2){const value=view.getUint16(offset,true);if(!value||options.includes(value))throw new Error('Invalid charge limit options.');options.push(value);}
 if(!options.includes(selected))throw new Error('Unknown selected charge limit.');
 return {selected,options};
}
export function encodeChargeLimit(value,options){
 if(!Number.isInteger(value)||!options.includes(value))throw new Error('Select a charge limit offered by Highboy.');
 const data=new Uint8Array(2);new DataView(data.buffer).setUint16(0,value,true);return data;
}
