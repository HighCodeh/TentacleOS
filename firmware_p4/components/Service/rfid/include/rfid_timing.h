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

#ifndef RFID_TIMING_H
#define RFID_TIMING_H

#include "rfid_service.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_TIMING_HZ_SIZE      sizeof("000000.0000")
#define RFID_TIMING_PERCENT_SIZE sizeof("00.0000")

typedef enum { RFID_TIMING_TARGET, RFID_TIMING_TICKS, RFID_TIMING_COUNT } rfid_timing_units_t;

typedef struct {
  rfid_service_drive_t target;
  rfid_service_drive_t timer;
  uint16_t divider_q8;
  uint16_t high_ticks;
} rfid_timing_t;

typedef struct {
  char hz[RFID_TIMING_HZ_SIZE];
  char duty_percent[RFID_TIMING_PERCENT_SIZE];
} rfid_timing_text_t;

/** Convert Hz and permille or Q8 divider and high ticks without reserving the radio. */
esp_err_t rfid_timing_preview(rfid_timing_units_t units,
                              uint32_t first,
                              uint16_t second,
                              rfid_timing_t *out_preview);

/** Format the theoretical LEDC ratios to four decimal places, without units or feedback. */
esp_err_t
rfid_timing_format(uint32_t divider_q8, uint16_t high_ticks, rfid_timing_text_t *out_text);

/** Move one timer coordinate within the allowed range, leaving the other target unchanged. */
esp_err_t rfid_timing_step(rfid_service_drive_t *target, bool is_divider, int16_t delta);

#ifdef __cplusplus
}
#endif

#endif
