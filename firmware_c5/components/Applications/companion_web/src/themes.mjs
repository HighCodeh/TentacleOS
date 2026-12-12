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

import { checkedUpdate } from './checked_update.mjs';

export const builtinThemes=[['default','Default'],['cyber_blue','Cyber Blue']];
export function encodeTheme(name) {
 const bytes=new TextEncoder().encode(name);
 if(!bytes.length||bytes.length>=32||name.startsWith('.')||/[\\/\0]/.test(name))throw new Error('Invalid theme name.');
 return bytes;
}
export function themeFromPath(path) {
 const match=/^\/sdcard\/themes\/([^/]+)\/theme\.(?:conf|json)$/.exec(path);
 if(!match)throw new Error('Choose theme.conf or theme.json inside /sdcard/themes/<name>/.');
 encodeTheme(match[1]);return match[1];
}

export function applyTheme(link,name,options={}) {
 return checkedUpdate(link,encodeTheme(name),{...options,startOp:0x4c,statusOp:0x64,label:'Theme'});
}
