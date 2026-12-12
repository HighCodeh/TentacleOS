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

const FILE_CHUNK = 3072;
const MAX_DOWNLOAD = 64 * 1024 * 1024;
const encoder = new TextEncoder();
const decoder = new TextDecoder('utf-8', {fatal:true,ignoreBOM:true});
const pathBytes = (path, readOnly=false) => {
  const bytes = encoder.encode(path);
  const allowed=path==='/sdcard'||path.startsWith('/sdcard/')||(readOnly&&(path==='/assets'||path.startsWith('/assets/')));
  if (!allowed || bytes.length >= 256 || path.includes('..') || path.includes('\0'))
    throw new Error('Choose a valid device path shorter than 256 bytes; flash assets are read-only.');
  return bytes;
};
function join(...parts) {
  const result = new Uint8Array(parts.reduce((size, part) => size + part.length, 0));
  let offset = 0;
  for (const part of parts) { result.set(part, offset); offset += part.length; }
  return result;
}
export function parseList(data) {
  if (data.length < 2) throw new Error('Invalid file list.');
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const count = view.getUint16(0, true), entries = [];
  let offset = 2;
  for (let index = 0; index < count; index++) {
    if (offset + 6 > data.length) throw new Error('Incomplete file list.');
    if(data[offset]>1)throw new Error('Invalid file type.');
    const directory = !!data[offset++], size = view.getUint32(offset, true); offset += 4;
    const length = data[offset++];
    if (offset + length > data.length) throw new Error('Invalid filename.');
    let name;
    try{name = decoder.decode(data.subarray(offset, offset + length));}
    catch{throw new Error('Invalid UTF-8 filename received.');}
    offset += length;
    if (!name || name.includes('/') || name.includes('\0') || name === '.' || name === '..')
      throw new Error('Invalid filename received.');
    entries.push({name, size, directory});
  }
  if (offset !== data.length) throw new Error('Unexpected file list data.');
  return entries;
}
export async function listPage(link, path, skip = 0) {
  if(!Number.isInteger(skip)||skip<0||skip>0xffffffff)throw new Error('Invalid directory offset.');
  const header = new Uint8Array(5);
  new DataView(header.buffer).setUint32(1, skip, true);
  return parseList(await link.command(0, 0x40, join(header, pathBytes(path,true))));
}
export async function listPageInfo(link, path, skip = 0) {
  if(!Number.isInteger(skip)||skip<0||skip>0xffffffff)throw new Error('Invalid directory offset.');
  const header = new Uint8Array(5);header[0]=1;
  new DataView(header.buffer).setUint32(1,skip,true);
  const data=await link.command(0,0x40,join(header,pathBytes(path,true)));
  if(data.length<3||data[0]>1)throw new Error('Invalid file page state.');
  const entries=parseList(data.subarray(1)),hasMore=!!data[0];
  if(hasMore&&!entries.length)throw new Error('File page cannot advance.');
  return {entries,hasMore};
}
export async function downloadFile(link, path, size, progress, isCancelled) {
  if (!Number.isInteger(size) || size < 0 || size > MAX_DOWNLOAD)
    throw new Error('Browser downloads are limited to 64 MiB. Use USB Storage for larger files.');
  return downloadRange(link,path,{offset:0,size},{progress,isCancelled});
}
function transferSession(link) {
  let ended=false;
  const lost=()=>{ended=true;};
  link.addEventListener?.('disconnected',lost);
  return {
    check(){if(ended||link.connected===false)throw new Error('File transfer connection ended. Reconnect and retry; a partial upload may remain on microSD.');},
    dispose(){link.removeEventListener?.('disconnected',lost);}
  };
}
export async function downloadRange(link,path,range,{progress=()=>{},isCancelled=()=>false}={}) {
  const {offset:start,size}=range;
  if(!Number.isInteger(start)||start<0||!Number.isInteger(size)||size<0||size>MAX_DOWNLOAD||start+size>0xffffffff)
    throw new Error('Invalid file range.');
  const chunks = [], name = pathBytes(path,true);
  let offset = 0;
  const session=transferSession(link);
  try {
  session.check();
  if(isCancelled())throw new Error('Download cancelled.');
  while (offset < size) {
    session.check();
    if (isCancelled()) throw new Error('Download cancelled.');
    const header = new Uint8Array(6), view = new DataView(header.buffer);
    view.setUint32(0, start + offset, true); view.setUint16(4, Math.min(FILE_CHUNK, size - offset), true);
    const data = await link.command(0, 0x42, join(header, name));
    session.check();
    if(isCancelled())throw new Error('Download cancelled.');
    if (!data.length || data.length > Math.min(FILE_CHUNK, size - offset))
      throw new Error('The file changed or could not be read completely.');
    chunks.push(data); offset += data.length; progress(offset, size);
  }
  session.check();
  return new Blob(chunks, {type: 'application/octet-stream'});
  } finally { session.dispose(); }
}
export async function uploadFile(link, path, file, progress, isCancelled) {
  if (!Number.isInteger(file.size) || file.size < 0 || file.size > 0xffffffff) throw new Error('This file exceeds the transfer size limit.');
  const name = pathBytes(path);
  let offset = 0;
  const session=transferSession(link);
  try {
  do {
    session.check();
    if (isCancelled()) throw new Error('Upload cancelled; the partial file remains on the microSD.');
    const expected = Math.min(FILE_CHUNK, file.size - offset);
    const data = new Uint8Array(await file.slice(offset, offset + expected).arrayBuffer());
    session.check();
    if (isCancelled()) throw new Error('Upload cancelled; the partial file remains on the microSD.');
    if (data.length !== expected) throw new Error('The source file changed or could not be read completely.');
    const header = new Uint8Array(7), view = new DataView(header.buffer);
    view.setUint32(0, offset, true); header[4] = offset === 0 ? 1 : 0;
    view.setUint16(5, name.length, true);
    const response = await link.command(0, 0x43, join(header, name, data));
    session.check();
    if (response.length !== 4 || new DataView(response.buffer, response.byteOffset, 4).getUint32(0, true) !== data.length)
      throw new Error('The device did not confirm a complete write.');
    offset += data.length;
    if (isCancelled()) throw new Error('Upload cancelled; acknowledged bytes remain on the microSD.');
    progress(offset, file.size);
  } while (offset < file.size);
  session.check();
  } finally { session.dispose(); }
}
