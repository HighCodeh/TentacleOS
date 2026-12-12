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

#ifndef NFC_CONFIG_SERVICE_H
#define NFC_CONFIG_SERVICE_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  NFC_CONFIG_FIELD_OFF,
  NFC_CONFIG_FIELD_ON,
  NFC_CONFIG_REGULATOR_AUTO,
  NFC_CONFIG_DIAGNOSTIC,
  NFC_CONFIG_POLL_SLOW,
  NFC_CONFIG_POLL_NORMAL,
  NFC_CONFIG_POLL_FAST,
  NFC_CONFIG_OPERATION_COUNT,
} nfc_config_operation_t;

typedef struct {
  bool running;
  bool ready;
  bool busy;
  bool stopping;
  bool field_on;
  bool diagnostic_valid;
  uint8_t identity;
  uint8_t amplitude;
  uint16_t regulator_mv;
  bool current_limit;
  bool manual_regulator;
  esp_err_t error;
  uint32_t revision;
  uint32_t guard_time_us;
  uint32_t fdt_min_us;
  bool validate_fdt;
} nfc_config_status_t;

esp_err_t nfc_config_service_start(const void *owner);
esp_err_t nfc_config_service_request(const void *owner, nfc_config_operation_t operation);
esp_err_t nfc_config_service_stop(const void *owner);
esp_err_t nfc_config_service_status(const void *owner, nfc_config_status_t *out_status);
bool nfc_config_service_is_active(const void *owner);

#ifdef __cplusplus
}
#endif
#endif
