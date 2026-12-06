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

#ifndef HUSB320_H
#define HUSB320_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  bool is_attached;
  uint8_t last_reg;       // Last accessed register on failure, zero on success/no transfer.
  uint16_t advertised_ma; // Zero means default USB current, not a negotiated budget.
} husb320_source_t;

#define HUSB320_HOST_VALID_ROLE   0x01U
#define HUSB320_HOST_VALID_STATUS 0x02U
#define HUSB320_HOST_VALID_TYPE   0x04U
#define HUSB320_HOST_VALID_CHECK  0x08U

typedef enum {
  HUSB320_HOST_NONE = 0,
  HUSB320_HOST_READY,
  HUSB320_HOST_LOCK,
  HUSB320_HOST_OWNERSHIP,
  HUSB320_HOST_IO,
  HUSB320_HOST_ROLE,
  HUSB320_HOST_STATUS,
  HUSB320_HOST_VOLTAGE_CHANGE,
  HUSB320_HOST_DETACHED,
  HUSB320_HOST_COUNT
} husb320_host_reason_t;

typedef struct {
  esp_err_t error;
  uint8_t role, status, type, check, valid, last_reg;
  husb320_host_reason_t reason;
  bool attached;
} husb320_host_sample_t;

/* Most recent failed or retried host sample; normal polls and role cleanup do
 * not replace it. A NACK leaves that register's validity bit clear. */
typedef struct {
  uint32_t sequence;
  int64_t sampled_at_us;
  uint8_t attempts;
  husb320_host_sample_t first, last;
} husb320_host_diagnostic_t;

// System-lifetime device; boot and the USB power worker serialize initialization.
esp_err_t husb320_init(void);
// Explicit USB host session; source advertises default current only.
esp_err_t husb320_set_host_mode(bool enabled);
esp_err_t husb320_host_attached(bool *out_attached);
bool husb320_host_mode(void);
esp_err_t husb320_read_source(husb320_source_t *out_source);
esp_err_t husb320_host_diagnostic_get(husb320_host_diagnostic_t *out_diagnostic);
const char *husb320_host_reason_name(husb320_host_reason_t reason);

#ifdef __cplusplus
}
#endif
#endif
