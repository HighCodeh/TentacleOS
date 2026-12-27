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

#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "time_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TIME_SYNC_DISPLAY_SIZE 40U

typedef struct {
  bool is_automatic;
  uint8_t region;
  uint8_t zone;
} time_sync_preferences_t;

typedef struct {
  time_sync_preferences_t preferences;
  uint32_t ticket;
  uint32_t completed_ticket;
  esp_err_t error;
  esp_err_t network_error;
  uint32_t sample_age;
  uint32_t stack_minimum;
  bool is_ready;
  bool is_busy;
  bool is_connected;
  bool is_ntp_active;
  bool is_synchronized;
  uint8_t source;
  char local_time[TIME_SYNC_DISPLAY_SIZE];
} time_sync_snapshot_t;

esp_err_t time_sync_start(void);
esp_err_t time_sync_save(const time_sync_preferences_t *preferences, uint32_t *out_ticket);
esp_err_t time_sync_request(uint32_t *out_ticket);
esp_err_t time_sync_manual(time_t epoch, uint32_t *out_ticket);
esp_err_t time_sync_reload(uint32_t *out_ticket);
void time_sync_snapshot(time_sync_snapshot_t *out_snapshot);

#ifdef __cplusplus
}
#endif
#endif
