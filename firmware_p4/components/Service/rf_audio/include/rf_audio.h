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

#ifndef RF_AUDIO_H
#define RF_AUDIO_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
  RF_AUDIO_IDLE,
  RF_AUDIO_LISTENING,
  RF_AUDIO_RECEIVING,
  RF_AUDIO_PLAYING,
  RF_AUDIO_DONE,
  RF_AUDIO_ERROR,
  RF_AUDIO_STOPPING,
  RF_AUDIO_PHASE_COUNT
} rf_audio_phase_t;
typedef struct {
  rf_audio_phase_t phase;
  bool active, integrity_ok;
  bool live;
  uint32_t received, total, packets, bad_crc, duplicates, rejected, crc, session;
  uint32_t played_samples;
  uint32_t missing_samples, start_latency_ms;
  int16_t rssi_half_dbm;
  esp_err_t error, cleanup_error;
  char name[33];
} rf_audio_status_t;
esp_err_t rf_audio_session_start(const void *owner, bool live);
esp_err_t rf_audio_session_stop(const void *owner);
bool rf_audio_session_is_active(const void *owner);
esp_err_t rf_audio_start(void);
esp_err_t rf_audio_start_live(void);
void rf_audio_stop(void);
void rf_audio_get_status(rf_audio_status_t *status);
#ifdef __cplusplus
}
#endif
#endif
