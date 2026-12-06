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

#include "wallpaper_codec.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
int main(void) {
  uint8_t header[24] = {'H','W','P','1', 240,0,64,1,12,0,0,0,24,0,0,0};
  wallpaper_info_t info;
  assert(wallpaper_codec_header(header, sizeof(header), &info));
  assert(info.width == 240 && info.height == 320 && info.fps == 12 && info.frames == 24);
  assert(!wallpaper_codec_header(header, 23, &info));
  header[20] = 1; assert(!wallpaper_codec_header(header, 24, &info)); header[20] = 0;
  header[8] = 25; assert(!wallpaper_codec_header(header, 24, &info)); header[8] = 12;
  header[4] = 65; header[5] = 1; assert(!wallpaper_codec_header(header, 24, &info));
  header[4]=240;header[5]=0;header[8]=1;header[12]=60;
  assert(wallpaper_codec_header(header,24,&info));
  header[12]=61;assert(!wallpaper_codec_header(header,24,&info));
  header[8]=24;header[12]=160;header[13]=5;
  assert(wallpaper_codec_header(header,24,&info));
  header[12]=161;assert(!wallpaper_codec_header(header,24,&info));
  uint16_t pixels[4] = {0};
  uint8_t raw[] = {0,0x34,0x12,0xCD,0xAB,0,0,0xFF,0xFF};
  assert(wallpaper_codec_frame(raw, sizeof(raw), pixels, 4));
  assert(pixels[0] == 0x1234 && pixels[1] == 0xABCD && pixels[3] == 0xFFFF);
  assert(!wallpaper_codec_frame(raw, sizeof(raw)-1, pixels, 4));
  uint8_t runs[] = {1,2,0,0x34,0x12,2,0,0xFF,0xFF};
  assert(wallpaper_codec_frame(runs, sizeof(runs), pixels, 4));
  assert(pixels[0] == pixels[1] && pixels[2] == pixels[3]);
  runs[1] = 0; assert(!wallpaper_codec_frame(runs, sizeof(runs), pixels, 4));
  runs[1] = 5; assert(!wallpaper_codec_frame(runs, sizeof(runs), pixels, 4));
  runs[1] = 1; assert(!wallpaper_codec_frame(runs, sizeof(runs), pixels, 4));
  runs[0] = 9; assert(!wallpaper_codec_frame(runs, sizeof(runs), pixels, 4));
  uint32_t seed = 1234;
  for (unsigned n = 0; n < 20000; ++n) {
    uint8_t fuzz[33];
    for (unsigned i = 0; i < sizeof(fuzz); ++i) { seed = seed * 1664525U + 1013904223U; fuzz[i] = seed >> 24; }
    wallpaper_codec_header(fuzz, sizeof(fuzz), &info);
    wallpaper_codec_frame(fuzz, n % sizeof(fuzz), pixels, 4);
  }
  puts("PASS: wallpaper header bounds, raw/RLE frames, truncation, malformed runs, 20000 fuzz cases");
}
