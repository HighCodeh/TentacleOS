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

#ifndef OTA_MIGRATION_H
#define OTA_MIGRATION_H

#include "ota_recovery.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_MIGRATION_TABLE_SIZE 0xc00U
#define OTA_MIGRATION_HASH_SIZE 32U
#define OTA_MIGRATION_MARKER "HIGHBOY_RECOVERY_V2"

typedef struct {
  const void *table;
  uint32_t image_size;
  uint8_t image_sha[OTA_MIGRATION_HASH_SIZE];
} ota_migration_plan_t;

typedef struct {
  bool active;
  uint32_t written;
  uint32_t size;
  uint32_t address;
} ota_migration_status_t;

bool ota_migration_available(void);
esp_err_t ota_migration_validate(const ota_migration_plan_t *plan, uint32_t *out_address);
/* Caller owns power policy, verified SD backup, exclusive update workflow and internal stack. */
esp_err_t ota_migration_begin(const ota_migration_plan_t *plan);
esp_err_t ota_migration_write(uint32_t offset, const void *data, size_t size);
esp_err_t ota_migration_finish(void);
void ota_migration_get(ota_migration_status_t *out_status);
esp_err_t ota_migration_recovery_state(ota_recovery_state_t *out_state);
esp_err_t ota_migration_startup(void);
esp_err_t ota_migration_confirm(void);

#ifdef __cplusplus
}
#endif
#endif
