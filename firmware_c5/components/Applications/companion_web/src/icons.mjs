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

const paths = {
  nfc:'M4 3h16v18H4zM8 8a6 6 0 0 1 0 8M11 6a9 9 0 0 1 0 12',
  rfid:'M3 3h8l10 10-8 8L3 11zM7 7h.01M11 9l4 4M9 11l4 4',
  infrared:'M8 3h8v18H8zM11 7h2M11 11h2M11 15h2M4 6 2 4M20 6l2-2',
  subghz:'M2 14h3l2-8 4 14 4-16 3 10h4',
  lora:'M12 21V8M8 21h8M9 5a5 5 0 0 0 0 8M15 5a5 5 0 0 1 0 8M5 2a10 10 0 0 0 0 14M19 2a10 10 0 0 1 0 14',
  gpio:'M6 6h12v12H6zM9 2v4M15 2v4M9 18v4M15 18v4M2 9h4M2 15h4M18 9h4M18 15h4',
  player:'M5 3v18l16-9z',
  dev:'m8 5-6 7 6 7M16 5l6 7-6 7M14 3l-4 18',
  scripts:'M5 2h10l4 4v16H5zM15 2v5h4M8 12l3 3-3 3M13 18h3',
  home:'M3 10 12 3l9 7v11h-6v-7H9v7H3z',
  wifi:'M2 8a16 16 0 0 1 20 0M5 12a11 11 0 0 1 14 0M8 16a6 6 0 0 1 8 0M12 20h.01',
  bluetooth:'m7 7 10 10-5 5V2l5 5L7 17',
  radio:'M8 5a10 10 0 0 0 0 14M16 5a10 10 0 0 1 0 14M10 8a5 5 0 0 0 0 8M14 8a5 5 0 0 1 0 8M12 12h.01',
  folder:'M3 5h6l2 3h10v12H3z',
  screen:'M3 3h18v14H3zM8 21h8M12 17v4',
  terminal:'m5 7 5 5-5 5M13 17h6',
  settings:'M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8M12 2v3M12 19v3M2 12h3M19 12h3M5 5l2 2M17 17l2 2M5 19l2-2M17 7l2-2',
  update:'M4 10a8 8 0 1 1 1 8M4 3v7h7',
  led:'M8 16c0-4-3-4-3-8a7 7 0 0 1 14 0c0 4-3 4-3 8zM9 20h6',
  usb:'M12 22V3m-3 3 3-3 3 3M12 15l6-4V7M12 18l-6-4V9',
};
export const icon = name => `<svg class="icon" viewBox="0 0 24 24" aria-hidden="true"><path d="${paths[name] || paths.radio}"/></svg>`;

