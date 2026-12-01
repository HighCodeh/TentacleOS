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

#ifndef POWER_SLEEP_H
#define POWER_SLEEP_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  bool is_pending;
  uint32_t remaining_seconds;
  const char *reason;
  esp_err_t error;
} power_sleep_status_t;

power_sleep_status_t power_sleep_get_status(void);

// Arm a bounded manual request, or cancel it; existing idle/resource guards still apply.
void power_sleep_request_deep(bool is_requested);

// Thread-safe one-shot display request, consumed only by the UI timer.
void power_sleep_request_light(void);
bool power_sleep_take_light_request(void);

// UI publishes only a snapshot; hardware/storage work never holds the LVGL lock.
void power_sleep_update_ui(bool is_idle_screen,
                           bool is_display_asleep,
                           uint32_t activity_ms,
                           bool is_manual_screen);
// Single board-service worker, after its SPI idle request and outside its poll gate.
void power_sleep_process(void);
// Periodic storage diagnostics wait until the display wakes.
bool power_sleep_defer_storage_health(void);

#ifdef __cplusplus
}
#endif
#endif
