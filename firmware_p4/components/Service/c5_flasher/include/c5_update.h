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

#ifndef C5_UPDATE_H
#define C5_UPDATE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  C5_UPDATE_IDLE = 0,
  C5_UPDATE_STARTING,
  C5_UPDATE_RUNNING,
  C5_UPDATE_RELEASING,
  C5_UPDATE_COMPLETE,
  C5_UPDATE_ERROR,
  C5_UPDATE_COUNT
} c5_update_state_t;

typedef struct {
  uint32_t generation;
  c5_update_state_t state;
  esp_err_t result;
  uint32_t sent;
  uint32_t total;
  bool is_active;
} c5_update_snapshot_t;

// Updates from the native SD path; admitted work survives screen closure.
esp_err_t c5_update_start(uint32_t *out_generation);
void c5_update_get(c5_update_snapshot_t *out_snapshot);

#ifdef __cplusplus
}
#endif
#endif
