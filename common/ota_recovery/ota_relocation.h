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

#ifndef OTA_RELOCATION_H
#define OTA_RELOCATION_H

#include "ota_recovery.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_RELOCATION_MOVES 16U
#define OTA_RELOCATION_EXTENTS 32U
#define OTA_RELOCATION_FLASH_MAX 0x1000000U
#define OTA_RELOCATION_BITMAP_SIZE (OTA_RELOCATION_FLASH_MAX / OTA_RECOVERY_SECTOR / 8U)
#define OTA_RELOCATION_MAGIC 0x48524432U
#define OTA_RELOCATION_PART_MAGIC 0x50aaU
#define OTA_RELOCATION_APP_ALIGN 0x10000U
#define OTA_RELOCATION_APP 0U
#define OTA_RELOCATION_DATA 1U
#define OTA_RELOCATION_OTA 0U
#define OTA_RELOCATION_JOURNAL 0x40U
#define OTA_RELOCATION_OTA_MIN 0x10U
#define OTA_RELOCATION_APP_COUNT 2U
#define OTA_RELOCATION_LABEL_SIZE 16U

typedef struct {
  uint16_t magic;
  uint8_t type;
  uint8_t subtype;
  uint32_t address;
  uint32_t size;
  uint8_t label[OTA_RELOCATION_LABEL_SIZE];
  uint32_t flags;
} ota_relocation_partition_t;

typedef struct {
  uint32_t source;
  uint32_t destination;
  uint32_t source_size;
  uint32_t destination_size;
} ota_relocation_move_t;

typedef struct {
  uint32_t address;
  uint32_t size;
} ota_relocation_extent_t;

typedef struct {
  uint32_t magic;
  uint32_t flash_size;
  uint32_t old_otadata;
  uint32_t new_otadata;
  uint32_t move_count;
  uint32_t extent_count;
  ota_relocation_move_t moves[OTA_RELOCATION_MOVES];
  ota_relocation_extent_t extents[OTA_RELOCATION_EXTENTS];
  uint32_t crc;
} ota_relocation_plan_t;

typedef struct {
  const ota_relocation_partition_t *old_table;
  const ota_relocation_partition_t *new_table;
  uint32_t old_count;
  uint32_t new_count;
  uint32_t flash_size;
  uint32_t fallback_address;
  uint32_t fallback_size;
  uint32_t candidate_address;
  uint32_t candidate_size;
} ota_relocation_layout_t;

typedef struct {
  uint32_t magic;
  uint32_t plan_crc;
  uint32_t data_crc;
  uint8_t bitmap[OTA_RELOCATION_BITMAP_SIZE];
  uint32_t crc;
} ota_relocation_snapshot_t;

typedef struct {
  void (*yield)(void);
  ota_relocation_snapshot_t snapshot;
  uint8_t buffer[OTA_RECOVERY_SECTOR];
  uint8_t verify[OTA_RECOVERY_SECTOR];
} ota_relocation_workspace_t;

esp_err_t ota_relocation_build(const ota_relocation_layout_t *layout,
                               ota_relocation_plan_t *out_plan);
esp_err_t ota_relocation_measure(const ota_recovery_io_t *io,
                                 const ota_relocation_plan_t *plan,
                                 ota_relocation_workspace_t *workspace);
esp_err_t ota_relocation_stage(const ota_recovery_io_t *io,
                               const ota_relocation_plan_t *plan,
                               ota_relocation_workspace_t *workspace);
esp_err_t ota_relocation_apply(const ota_recovery_io_t *io,
                               const ota_relocation_plan_t *plan,
                               ota_relocation_workspace_t *workspace, bool is_rollback);

#ifdef __cplusplus
}
#endif
#endif
