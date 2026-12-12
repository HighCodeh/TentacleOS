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

export const ledColorNames=['info','warning','error'];
const COLOR_BYTES=4;
export function parseLEDColors(data){
 if(data.length!==ledColorNames.length*COLOR_BYTES)throw new Error('Invalid LED colors response.');
 const view=new DataView(data.buffer,data.byteOffset,data.length);
 return ledColorNames.map((_,index)=>{const value=view.getUint32(index*COLOR_BYTES,true);if(value>0xffffff)throw new Error('Invalid LED RGB color.');return '#'+value.toString(16).padStart(6,'0');});
}
export function encodeLEDColors(colors){
 if(colors.length!==ledColorNames.length||colors.some(color=>!/^#[0-9a-f]{6}$/i.test(color)))throw new Error('Choose valid LED colors.');
 const bytes=new Uint8Array(ledColorNames.length*COLOR_BYTES),view=new DataView(bytes.buffer);
 colors.forEach((color,index)=>view.setUint32(index*COLOR_BYTES,parseInt(color.slice(1),16),true));return bytes;
}
