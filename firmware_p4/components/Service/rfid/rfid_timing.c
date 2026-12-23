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

#include "rfid_timing.h"

#include <stdio.h>

#include "esp_log.h"

#include "lf_rfid.h"

#define DIVIDER_FRACTION_BITS 8U
#define DECIMAL_SCALE         10000U
#define PERCENT_SCALE         100U

_Static_assert(LF_RFID_TIMER_PERIOD_TICKS == (1U << DIVIDER_FRACTION_BITS),
               "Only equal LEDC resolution and divider precision cancel");

static const char *TAG = "RFID_TIMING";

static uint32_t reciprocal(uint32_t value);
static bool valid_ticks(uint32_t divider, uint16_t high);
static esp_err_t format_ratio(uint32_t numerator, uint16_t divisor, char *out_text, size_t size);

esp_err_t rfid_timing_preview(rfid_timing_units_t units,
                              uint32_t first,
                              uint16_t second,
                              rfid_timing_t *out_preview) {
  if (!out_preview) {
    ESP_LOGD(TAG, "Missing timer preview destination");
    return ESP_ERR_INVALID_ARG;
  }
  *out_preview = (rfid_timing_t){0};
  uint32_t divider = first;
  uint16_t high = second;
  if (units == RFID_TIMING_TARGET) {
    if (!lf_rfid_drive_valid(first, second))
      return ESP_ERR_INVALID_ARG;
    divider = reciprocal(first);
    high = lf_rfid_timer_high_ticks(second);
  } else if (units != RFID_TIMING_TICKS || !valid_ticks(divider, high)) {
    return ESP_ERR_INVALID_ARG;
  }

  rfid_service_drive_t timer = {.frequency_hz = reciprocal(divider),
                                .duty_permille = lf_rfid_timer_duty_permille(high)};
  rfid_service_drive_t target = {.frequency_hz = first, .duty_permille = second};
  if (units == RFID_TIMING_TICKS) {
    // At the upper boundary the nearest timer rate is higher than the legal request.
    target = timer;
    if (target.frequency_hz > LF_RFID_MAX_HZ)
      target.frequency_hz = LF_RFID_MAX_HZ;
    if (target.frequency_hz < LF_RFID_MIN_HZ)
      target.frequency_hz = LF_RFID_MIN_HZ;
    if (target.duty_permille > LF_RFID_MAX_DUTY_PERMILLE) {
      target.duty_permille = LF_RFID_MAX_DUTY_PERMILLE;
    }
    if (target.duty_permille < LF_RFID_MIN_DUTY_PERMILLE) {
      target.duty_permille = LF_RFID_MIN_DUTY_PERMILLE;
    }
  }
  out_preview->target = target;
  out_preview->timer = timer;
  out_preview->divider_q8 = (uint16_t)divider;
  out_preview->high_ticks = high;
  return ESP_OK;
}

esp_err_t
rfid_timing_format(uint32_t divider_q8, uint16_t high_ticks, rfid_timing_text_t *out_text) {
  if (!out_text)
    return ESP_ERR_INVALID_ARG;
  *out_text = (rfid_timing_text_t){0};
  if (!valid_ticks(divider_q8, high_ticks))
    return ESP_ERR_INVALID_ARG;

  rfid_timing_text_t model = {0};
  esp_err_t error =
      format_ratio(LF_RFID_TIMER_SOURCE_HZ, (uint16_t)divider_q8, model.hz, sizeof(model.hz));
  if (error != ESP_OK)
    return error;
  error = format_ratio(PERCENT_SCALE * high_ticks,
                       LF_RFID_TIMER_PERIOD_TICKS,
                       model.duty_percent,
                       sizeof(model.duty_percent));
  if (error == ESP_OK)
    *out_text = model;
  return error;
}

esp_err_t rfid_timing_step(rfid_service_drive_t *target, bool is_divider, int16_t delta) {
  if (!target)
    return ESP_ERR_INVALID_ARG;
  rfid_timing_t plan;
  esp_err_t error =
      rfid_timing_preview(RFID_TIMING_TARGET, target->frequency_hz, target->duty_permille, &plan);
  if (error != ESP_OK)
    return error;
  uint16_t original = is_divider ? plan.divider_q8 : plan.high_ticks;
  int32_t lower =
      is_divider ? reciprocal(LF_RFID_MAX_HZ) : lf_rfid_timer_high_ticks(LF_RFID_MIN_DUTY_PERMILLE);
  int32_t upper =
      is_divider ? reciprocal(LF_RFID_MIN_HZ) : lf_rfid_timer_high_ticks(LF_RFID_MAX_DUTY_PERMILLE);
  int32_t next = (int32_t)original + delta;
  if (next < lower)
    next = lower;
  if (next > upper)
    next = upper;
  if (next == original)
    return ESP_OK;
  error = rfid_timing_preview(RFID_TIMING_TICKS,
                              is_divider ? (uint16_t)next : plan.divider_q8,
                              is_divider ? plan.high_ticks : (uint16_t)next,
                              &plan);
  if (error != ESP_OK)
    return error;
  if (is_divider)
    target->frequency_hz = plan.target.frequency_hz;
  else
    target->duty_permille = plan.target.duty_permille;
  return ESP_OK;
}

static uint32_t reciprocal(uint32_t value) {
  return (LF_RFID_TIMER_SOURCE_HZ + value / 2U) / value;
}

static bool valid_ticks(uint32_t divider, uint16_t high) {
  return divider >= reciprocal(LF_RFID_MAX_HZ) && divider <= reciprocal(LF_RFID_MIN_HZ) &&
         high >= lf_rfid_timer_high_ticks(LF_RFID_MIN_DUTY_PERMILLE) &&
         high <= lf_rfid_timer_high_ticks(LF_RFID_MAX_DUTY_PERMILLE);
}

static esp_err_t format_ratio(uint32_t numerator, uint16_t divisor, char *out_text, size_t size) {
  // Scale only the remainder to stay in 32 bits. Round exact halves to even.
  uint32_t whole = numerator / divisor;
  uint32_t scaled = (numerator % divisor) * DECIMAL_SCALE;
  uint32_t fraction = scaled / divisor;
  uint32_t twice_remainder = (scaled % divisor) * 2U;
  if (twice_remainder > divisor || (twice_remainder == divisor && (fraction & 1U))) {
    ++fraction;
    if (fraction == DECIMAL_SCALE) {
      ++whole;
      fraction = 0;
    }
  }
  int written =
      snprintf(out_text, size, "%lu.%04lu", (unsigned long)whole, (unsigned long)fraction);
  return written > 0 && (size_t)written < size ? ESP_OK : ESP_ERR_INVALID_SIZE;
}
