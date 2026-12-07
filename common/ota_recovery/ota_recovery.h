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

#ifndef OTA_RECOVERY_H
#define OTA_RECOVERY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_RECOVERY_REVISION 2U
#define OTA_RECOVERY_BASE 0x12000U
#define OTA_RECOVERY_SIZE 0xe000U
#define OTA_RECOVERY_SECTOR 0x1000U
#define OTA_RECOVERY_TABLE 0x8000U
#define OTA_RECOVERY_OTADATA 0xf000U
#define OTA_RECOVERY_OLD_TABLE 0x12000U
#define OTA_RECOVERY_OLD_OTA 0x13000U
#define OTA_RECOVERY_NEW_TABLE 0x15000U
#define OTA_RECOVERY_NEW_OTA 0x16000U
#define OTA_RECOVERY_DESCRIPTOR 0x18000U
#define OTA_RECOVERY_ARMED 0x19000U
#define OTA_RECOVERY_TRIAL 0x1a000U
#define OTA_RECOVERY_COMMITTED 0x1b000U
#define OTA_RECOVERY_ROLLED_BACK 0x1c000U
#define OTA_RECOVERY_DATA_PLAN 0x1d000U
#define OTA_RECOVERY_DATA_SNAPSHOT 0x1e000U
#define OTA_RECOVERY_DATA_STAGED 0x1f000U
#define OTA_RECOVERY_DATA_APPLIED 0x1f010U
#define OTA_RECOVERY_DATA_RESTORED 0x1f020U
#define OTA_RECOVERY_CHUNK 256U
#define OTA_RECOVERY_SNAPSHOT_COUNT 4U
#define OTA_RECOVERY_MAGIC 0x48524a31U
#define OTA_RECOVERY_STAMP 0x48525331U

typedef struct {
  esp_err_t (*read)(uint32_t address, void *out_data, size_t length);
  esp_err_t (*write)(uint32_t address, const void *data, size_t length);
  esp_err_t (*erase)(uint32_t address, size_t length);
} ota_recovery_io_t;

typedef struct {
  uint32_t magic;
  uint32_t revision;
  uint32_t candidate_address;
  uint32_t candidate_size;
  uint32_t fallback_address;
  uint32_t old_otadata;
  uint32_t new_otadata;
  uint32_t relocation_crc;
  uint32_t snapshot_crc[OTA_RECOVERY_SNAPSHOT_COUNT];
  uint32_t crc;
} ota_recovery_descriptor_t;

typedef enum {
  OTA_RECOVERY_IDLE,
  OTA_RECOVERY_PREPARED,
  OTA_RECOVERY_PENDING,
  OTA_RECOVERY_TESTING,
  OTA_RECOVERY_ACCEPTED,
  OTA_RECOVERY_RESTORED,
  OTA_RECOVERY_COUNT
} ota_recovery_state_t;

uint32_t ota_recovery_crc(uint32_t crc, const void *data, size_t size);
esp_err_t ota_recovery_inspect(const ota_recovery_io_t *io,
                                ota_recovery_descriptor_t *out_descriptor,
                                ota_recovery_state_t *out_state);
/* Snapshots and all state sectors must be written/erased and verified before seal. */
esp_err_t ota_recovery_seal(const ota_recovery_io_t *io,
                            const ota_recovery_descriptor_t *descriptor);
esp_err_t ota_recovery_arm(const ota_recovery_io_t *io);
esp_err_t ota_recovery_data_ready(const ota_recovery_io_t *io, uint32_t address, bool *out_ready);
esp_err_t ota_recovery_data_mark(const ota_recovery_io_t *io, uint32_t address);
esp_err_t ota_recovery_abort(const ota_recovery_io_t *io);
esp_err_t ota_recovery_boot(const ota_recovery_io_t *io);
esp_err_t ota_recovery_confirm(const ota_recovery_io_t *io, uint32_t running_address);

#ifdef __cplusplus
}
#endif
#endif
