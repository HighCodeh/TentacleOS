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
#include <string.h>
#define U16_BYTES 2U
#define U32_BYTES 4U
#define BYTE_BITS 8U
#define FRAME_RAW 0U
#define FRAME_RLE 1U
static uint16_t get16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << BYTE_BITS);
}
static uint32_t get32(const uint8_t *p) {
  return get16(p) | ((uint32_t)get16(p + U16_BYTES) << (U16_BYTES * BYTE_BITS));
}
bool wallpaper_codec_header(const uint8_t *data, size_t size, wallpaper_info_t *out) {
  if (data == NULL || out == NULL || size != WALLPAPER_HEADER_BYTES || memcmp(data, "HWP1", 4) != 0)
    return false;
  wallpaper_info_t info = {.width = get16(data + 4),
                           .height = get16(data + 6),
                           .fps = get16(data + 8),
                           .frames = get32(data + 12)};
  if (get16(data + 10) != 0 || get32(data + 16) != 0 || get32(data + 20) != 0 || info.width == 0 ||
      info.height == 0 || info.width > WALLPAPER_MAX_DIM || info.height > WALLPAPER_MAX_DIM ||
      (uint32_t)info.width * info.height > WALLPAPER_MAX_PIXELS || info.fps == 0 ||
      info.fps > WALLPAPER_MAX_FPS || info.frames == 0 || info.frames > WALLPAPER_MAX_FRAMES ||
      info.frames > (uint32_t)info.fps * WALLPAPER_MAX_SECONDS)
    return false;
  *out = info;
  return true;
}
bool wallpaper_codec_frame(const uint8_t *data, size_t size, uint16_t *out, size_t pixels) {
  if (data == NULL || out == NULL || pixels == 0 || pixels > WALLPAPER_MAX_PIXELS || size == 0)
    return false;
  if (data[0] == FRAME_RAW) {
    if (size != 1 + pixels * U16_BYTES)
      return false;
    for (size_t i = 0; i < pixels; ++i)
      out[i] = get16(data + 1 + i * U16_BYTES);
    return true;
  }
  if (data[0] != FRAME_RLE || (size - 1) % U32_BYTES != 0)
    return false;
  size_t written = 0;
  for (size_t offset = 1; offset < size; offset += U32_BYTES) {
    uint16_t count = get16(data + offset), value = get16(data + offset + U16_BYTES);
    if (count == 0 || count > pixels - written)
      return false;
    for (size_t i = 0; i < count; ++i)
      out[written++] = value;
  }
  return written == pixels;
}
