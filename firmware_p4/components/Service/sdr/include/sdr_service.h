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

#ifndef SDR_SERVICE_H
#define SDR_SERVICE_H
#include "rtl_sdr_frontend.h"
#include "sdr_dsp.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SDR_STATE_IDLE     0U
#define SDR_STATE_UNPLUG   1U
#define SDR_STATE_WAIT     2U
#define SDR_STATE_SETUP    3U
#define SDR_STATE_LIVE     4U
#define SDR_STATE_STOPPING 5U
#define SDR_STATE_ERROR    6U
typedef struct {
  uint32_t frequency_hz, sample_rate;
  int16_t gain_tenth_db, ppm, squelch_dbfs;
  uint8_t mode, volume;
  bool automatic_gain, test_pattern;
} sdr_config_t;
typedef struct {
  uint32_t state, sequence, error, actual_rate, applied_frequency, bytes_per_second, blocks;
  uint64_t received_bytes;
  uint32_t pattern_errors, clipped_per_mille;
  rtl_sdr_identity_t identity;
  int16_t bins[SDR_BINS];
  char detail[64];
} sdr_snapshot_t;
esp_err_t sdr_service_start(const sdr_config_t *config);
esp_err_t sdr_service_configure(const sdr_config_t *config);
void sdr_service_get(sdr_snapshot_t *out);
void sdr_service_stop(void);
bool sdr_service_running(void);
#ifdef __cplusplus
}
#endif
#endif
