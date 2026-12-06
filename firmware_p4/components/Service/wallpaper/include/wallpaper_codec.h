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

#ifndef WALLPAPER_CODEC_H
#define WALLPAPER_CODEC_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define WALLPAPER_HEADER_BYTES   24U
#define WALLPAPER_MAX_PIXELS     76800U
#define WALLPAPER_MAX_DIM        320U
#define WALLPAPER_MAX_FPS        24U
#define WALLPAPER_MAX_SECONDS    60U
#define WALLPAPER_MAX_FRAMES     1440U
#define WALLPAPER_MAX_FILE_BYTES (128U * 1024U * 1024U)
typedef struct {
  uint16_t width, height, fps;
  uint32_t frames;
} wallpaper_info_t;
bool wallpaper_codec_header(const uint8_t *data, size_t size, wallpaper_info_t *out);
bool wallpaper_codec_frame(const uint8_t *data, size_t size, uint16_t *out, size_t pixels);
#ifdef __cplusplus
}
#endif
#endif
