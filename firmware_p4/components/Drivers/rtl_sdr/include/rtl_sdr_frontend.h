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

#ifndef RTL_SDR_FRONTEND_H
#define RTL_SDR_FRONTEND_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
#define RTL_SDR_XTAL_HZ    28800000U
#define RTL_SDR_GAIN_COUNT 32U
typedef struct {
  bool input;
  uint16_t value, index, length;
  uint8_t *data;
} rtl_sdr_control_t;
typedef int (*rtl_sdr_control_cb_t)(void *context, const rtl_sdr_control_t *request);
typedef struct {
  uint32_t frequency_hz, sample_rate;
  int16_t gain_tenth_db, ppm;
  bool automatic_gain;
} rtl_sdr_config_t;
typedef struct {
  char tuner[16];
  uint32_t minimum_hz, maximum_hz, actual_rate;
  int16_t gains[RTL_SDR_GAIN_COUNT];
  uint8_t gain_count;
} rtl_sdr_identity_t;
// All calls are serialized by the USB owner. Transport returns length or a negative error.
esp_err_t rtl_sdr_frontend_init(rtl_sdr_control_cb_t transfer, void *context);
esp_err_t rtl_sdr_frontend_configure(const rtl_sdr_config_t *config);
esp_err_t rtl_sdr_frontend_reset(bool test_pattern);
void rtl_sdr_frontend_identity(rtl_sdr_identity_t *out);
#ifdef __cplusplus
}
#endif
#endif
