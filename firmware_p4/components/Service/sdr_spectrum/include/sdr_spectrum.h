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

#ifndef SDR_SPECTRUM_H
#define SDR_SPECTRUM_H
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SDR_SPECTRUM_BINS      256
#define SDR_SPECTRUM_CENTER_HZ 433920000U
#define SDR_SPECTRUM_RATE_HZ   1024000U
typedef enum {
  SDR_SPECTRUM_STARTING,
  SDR_SPECTRUM_UNPLUG,
  SDR_SPECTRUM_WAITING,
  SDR_SPECTRUM_TUNING,
  SDR_SPECTRUM_RECEIVING,
  SDR_SPECTRUM_STOPPING,
  SDR_SPECTRUM_ERROR,
  SDR_SPECTRUM_STATE_COUNT
} sdr_spectrum_state_t;
typedef struct {
  uint32_t state, sequence, sample_rate_hz, center_hz;
  esp_err_t error;
  int8_t dbfs[SDR_SPECTRUM_BINS];
} sdr_spectrum_frame_t;
esp_err_t sdr_spectrum_start(void *owner, uint32_t *out_session);
esp_err_t sdr_spectrum_poll(void *owner, uint32_t session, sdr_spectrum_frame_t *out_frame);
esp_err_t sdr_spectrum_stop(void *owner, uint32_t session);
esp_err_t
sdr_spectrum_diagnostics(void *owner, uint32_t session, char *out_stage, uint32_t capacity);
void sdr_spectrum_cancel_owner(void *owner);
#ifdef __cplusplus
}
#endif
#endif
