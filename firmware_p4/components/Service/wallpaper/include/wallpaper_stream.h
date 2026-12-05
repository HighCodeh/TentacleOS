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

#ifndef WALLPAPER_STREAM_H
#define WALLPAPER_STREAM_H
#include "esp_err.h"
#include "wallpaper_codec.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct wallpaper_stream wallpaper_stream_t;
typedef struct {
  wallpaper_info_t info;
  uint32_t version;
  esp_err_t error;
} wallpaper_snapshot_t;
esp_err_t wallpaper_stream_open(const char *path, wallpaper_stream_t **out);
esp_err_t wallpaper_stream_copy(wallpaper_stream_t *stream,
                                uint16_t *pixels,
                                size_t capacity,
                                wallpaper_snapshot_t *out);
void wallpaper_stream_pause(wallpaper_stream_t *stream, bool paused);
void wallpaper_stream_close(wallpaper_stream_t *stream);
#ifdef __cplusplus
}
#endif
#endif
