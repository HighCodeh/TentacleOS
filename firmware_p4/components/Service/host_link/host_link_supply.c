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

#include "host_link_supply.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "battery_service.h"
#include "spi_protocol.h"

#define SUPPLY_BYTES         22U
#define SUPPLY_VALUES_OFFSET 4U
#define SUPPLY_AGE_OFFSET    18U
#define SUPPLY_MS_DIVISOR    1000U
#define SUPPLY_VALID         (1U << 0)
#define SUPPLY_ADC_VALID     (1U << 1)
#define SUPPLY_POWER_GOOD    (1U << 2)
#define SUPPLY_OTG           (1U << 3)
#define SUPPLY_CURRENT_DPM   (1U << 4)
#define SUPPLY_VOLTAGE_DPM   (1U << 5)
#define SUPPLY_THERMAL       (1U << 6)
#define SUPPLY_HIZ           (1U << 7)

static const char *TAG = "HOST_SUPPLY";

uint8_t host_supply_handle(uint16_t command,
                           const uint8_t *payload,
                           uint16_t length,
                           uint8_t *out,
                           uint16_t capacity,
                           uint16_t *out_length) {
  (void)payload;
  (void)TAG;
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command != SPI_ID_HOST_SUPPLY_STATUS)
    return SPI_STATUS_UNSUPPORTED;
  if (out == NULL || length != 0 || capacity < SUPPLY_BYTES)
    return SPI_STATUS_INVALID_ARG;
  battery_charge_snapshot_t snapshot = {0};
  bool is_valid = battery_service_get_charge(&snapshot);
  memset(out, 0, SUPPLY_BYTES);
  out[0] = 1;
  int64_t now = esp_timer_get_time();
  uint64_t age = snapshot.sampled_at_us > 0 && now >= snapshot.sampled_at_us
                     ? (uint64_t)(now - snapshot.sampled_at_us) / SUPPLY_MS_DIVISOR
                     : UINT32_MAX;
  uint32_t age_ms = age > UINT32_MAX ? UINT32_MAX : (uint32_t)age;
  memcpy(out + SUPPLY_AGE_OFFSET, &age_ms, sizeof(age_ms));
  if (is_valid) {
    const bq25896_telem_t *t = &snapshot.charger;
    out[1] = SUPPLY_VALID | (t->adc_valid ? SUPPLY_ADC_VALID : 0) |
             (t->power_good ? SUPPLY_POWER_GOOD : 0) | (t->otg_enabled ? SUPPLY_OTG : 0) |
             (t->input_current_dpm ? SUPPLY_CURRENT_DPM : 0) |
             (t->input_voltage_dpm ? SUPPLY_VOLTAGE_DPM : 0) |
             (t->thermal_regulation ? SUPPLY_THERMAL : 0) | (t->hiz_enabled ? SUPPLY_HIZ : 0);
    out[2] = (uint8_t)t->vbus;
    const uint16_t values[] = {t->input_current_limit_ma,
                               t->effective_input_limit_ma,
                               t->adc_valid ? t->vbus_mv : 0,
                               t->adc_valid ? t->vsys_mv : 0,
                               t->input_voltage_limit_mv,
                               t->boost_current_limit_ma,
                               t->boost_voltage_mv};
    memcpy(out + SUPPLY_VALUES_OFFSET, values, sizeof(values));
  }
  *out_length = SUPPLY_BYTES;
  return SPI_STATUS_OK;
}
