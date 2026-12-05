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

#ifndef THERMAL_SERVICE_H
#define THERMAL_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define THERMAL_PIXELS       768U
#define THERMAL_WIDTH        32U
#define THERMAL_HEIGHT       24U
#define THERMAL_DETAIL_BYTES 64U

typedef enum {
  THERMAL_STATE_IDLE = 0,
  THERMAL_STATE_UNPLUG,
  THERMAL_STATE_WAIT,
  THERMAL_STATE_SETUP,
  THERMAL_STATE_LIVE,
  THERMAL_STATE_STOPPING,
  THERMAL_STATE_ERROR,
  THERMAL_STATE_COUNT
} thermal_state_t;

typedef struct {
  uint32_t state;
  int32_t error;
  uint32_t sequence, frame_age_ms, frames, bytes, dropped, bad_frames;
  uint32_t fps_milli;
  uint16_t usb_vid, usb_pid, width, height;
  uint16_t min_index, max_index;
  uint8_t connected, has_frame, running, reserved;
  int32_t ambient_centi_c, min_centi_c, max_centi_c, center_centi_c;
  int32_t pixels_centi_c[THERMAL_PIXELS];
  char detail[THERMAL_DETAIL_BYTES];
} thermal_snapshot_t;

esp_err_t thermal_service_start(void);
void thermal_service_stop(void);
bool thermal_service_running(void);
esp_err_t thermal_service_get(thermal_snapshot_t *out_snapshot);

#ifdef __cplusplus
}
#endif
#endif
