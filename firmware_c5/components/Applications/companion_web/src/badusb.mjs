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

export const keyboardLayouts=[[0,'US'],[1,'BR (ABNT2)']];
export function encodeBadUSBRun(path,target,layout) {
 if(![0,1].includes(target)||!keyboardLayouts.some(([id])=>id===layout))throw new Error('Invalid keyboard layout or output.');
 const bytes=new TextEncoder().encode(path);
 if(!/^\/(sdcard|assets)\//.test(path)||path.includes('..')||path.includes('\0')||!bytes.length||bytes.length>=160)throw new Error('Choose a valid script from Highboy.');
 const payload=new Uint8Array(bytes.length+2);payload[0]=target;payload[1]=layout;payload.set(bytes,2);return payload;
}
