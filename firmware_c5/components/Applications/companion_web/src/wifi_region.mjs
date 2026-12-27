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

const GET = 0x68, SET = 0x69, LIST = 0x6a;
const decoder = new TextDecoder('utf-8', {fatal: true});
const encoder = new TextEncoder();
const CHANNELS_5G = [36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,144,149,153,157,161,165,169,173,177];
const validCode = code => /^(?:01|[A-Z]{2})$/.test(code);

export function parseWiFiRegion(data) {
  if (!(data instanceof Uint8Array) || data.length !== 10 || data[0] !== 1 ||
      data[3] > 1 || data[4] < 1 || data[5] < 1 || data[4] + data[5] - 1 > 14)
    throw new Error('Invalid Wi-Fi region response. Refresh before retrying.');
  const code = decoder.decode(data.subarray(1, 3));
  const mask = new DataView(data.buffer, data.byteOffset, data.byteLength).getUint32(6, true);
  if (!validCode(code) || (mask & ~0x1ffffffe) !== 0)
    throw new Error('Invalid Wi-Fi region channels.');
  return {code, automatic: data[3] === 0, firstChannel: data[4],
    lastChannel: data[4] + data[5] - 1, channelMask: mask,
    channels5G: CHANNELS_5G.filter((_, index) => mask & (1 << (index + 1)))};
}

export async function readWiFiRegions(link, {isCancelled = () => false} = {}) {
  const regions = [], seen = new Set();
  let total = null;
  do {
    if (isCancelled()) return null;
    const data = await link.command(1, LIST, Uint8Array.of(regions.length));
    if (isCancelled()) return null;
    if (data.length < 3 || data[0] !== 1 || data[1] < 1 || data[1] > 64 ||
        (total !== null && total !== data[1]) || data[2] < 1 || data[2] > 6 ||
        regions.length + data[2] > data[1]) throw new Error('Invalid Wi-Fi region catalog.');
    total = data[1];
    let offset = 3;
    for (let index = 0; index < data[2]; index++) {
      if (offset + 3 > data.length) throw new Error('Truncated Wi-Fi region catalog.');
      const code = decoder.decode(data.subarray(offset, offset + 2));
      const length = data[offset + 2];
      offset += 3;
      if (!validCode(code) || seen.has(code) || length < 1 || length > 24 || offset + length > data.length)
        throw new Error('Invalid Wi-Fi region catalog entry.');
      const name = decoder.decode(data.subarray(offset, offset + length));
      if (/[\x00-\x1f\x7f]/.test(name)) throw new Error('Invalid Wi-Fi region name.');
      regions.push({code, name}); seen.add(code); offset += length;
    }
    if (offset !== data.length) throw new Error('Unexpected Wi-Fi region catalog data.');
  } while (regions.length < total);
  return regions;
}

export async function readWiFiRegion(link) {
  return parseWiFiRegion(await link.command(1, GET));
}

export async function applyWiFiRegion(link, code) {
  if (!validCode(code)) throw new Error('Select your country or region.');
  const state = parseWiFiRegion(await link.command(1, SET, encoder.encode(code)));
  if (state.code !== code || state.automatic)
    throw new Error('Region change was not confirmed. Refresh before retrying.');
  return state;
}
