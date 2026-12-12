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

#ifndef MEDIA_PLAYER_H
#define MEDIA_PLAYER_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
#define MEDIA_PLAYER_PATH_MAX 256U
typedef struct {
  bool active;
  bool paused;
  uint32_t position_ms;
  uint32_t duration_ms;
  uint32_t sample_rate;
  esp_err_t error;
} media_player_status_t;
esp_err_t media_player_start(const char *path, const void *owner);
bool media_player_is_owned_by(const void *owner);
void media_player_stop(const void *owner);
void media_player_pause(const void *owner, bool paused);
esp_err_t media_player_seek(const void *owner, uint32_t position_ms);
void media_player_status(media_player_status_t *out_status);
#ifdef __cplusplus
}
#endif
#endif
