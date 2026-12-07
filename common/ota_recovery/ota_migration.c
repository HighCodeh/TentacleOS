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

#include "ota_migration.h"
#include "ota_relocation.h"

#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>

#include "bootloader_common.h"
#include "esp_flash.h"
#include "esp_efuse.h"
#include "esp_flash_partitions.h"
#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_secure_boot.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "firmware_crypto.h"
#include "sdkconfig.h"

#define MIGRATION_APP_ALIGN 0x10000U
#define MIGRATION_APP_COUNT 2U
#define MIGRATION_SUBTYPE_MIN 0x10U
#define MIGRATION_RECOVERY_SUBTYPE 0x40U
#define MIGRATION_BUFFER_SIZE 4096U
#define MIGRATION_CRC_INITIAL UINT32_MAX
#define MIGRATION_LOCK_MS 1000U
#define MIGRATION_MARKER_STEP 128U

_Static_assert(sizeof(ota_relocation_partition_t) == sizeof(esp_partition_info_t), "partition ABI");
_Static_assert(sizeof(ota_relocation_plan_t) <= OTA_RECOVERY_SECTOR, "relocation journal size");
_Static_assert(sizeof(ota_relocation_snapshot_t) <= OTA_RECOVERY_SECTOR, "snapshot journal size");

static const char *TAG = "OTA_MIGRATION";
static StaticSemaphore_t s_mutex_buffer;
static SemaphoreHandle_t s_mutex;
static portMUX_TYPE s_init_lock = portMUX_INITIALIZER_UNLOCKED;
static ota_migration_status_t s_status;
static atomic_int s_capability = -1;
static uint8_t s_sha[OTA_MIGRATION_HASH_SIZE];

static esp_err_t read_flash(uint32_t address, void *out, size_t size) {
  return esp_flash_read(NULL, out, address, size);
}
static esp_err_t write_flash(uint32_t address, const void *data, size_t size) {
  return esp_flash_write(NULL, data, address, size);
}
static esp_err_t erase_flash(uint32_t address, size_t size) {
  return esp_flash_erase_region(NULL, address, size);
}
static const ota_recovery_io_t IO = {read_flash, write_flash, erase_flash};

static void yield_relocation(void) {
  vTaskDelay(1);
}

static bool lock(void) {
  portENTER_CRITICAL(&s_init_lock);
  if (s_mutex == NULL)
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buffer);
  portEXIT_CRITICAL(&s_init_lock);
  return xSemaphoreTake(s_mutex, pdMS_TO_TICKS(MIGRATION_LOCK_MS)) == pdTRUE;
}

static bool detect_bootloader(void) {
  if (CONFIG_PARTITION_TABLE_OFFSET != OTA_RECOVERY_TABLE ||
      esp_efuse_is_flash_encryption_enabled() || esp_secure_boot_enabled())
    return false;
  uint8_t buffer[MIGRATION_MARKER_STEP + sizeof(OTA_MIGRATION_MARKER)];
  for (uint32_t at = CONFIG_BOOTLOADER_OFFSET_IN_FLASH;
       at + sizeof(buffer) <= OTA_RECOVERY_TABLE; at += MIGRATION_MARKER_STEP) {
    if (read_flash(at, buffer, sizeof(buffer)) != ESP_OK)
      return false;
    for (size_t i = 0; i < MIGRATION_MARKER_STEP; i++)
      if (memcmp(buffer + i, OTA_MIGRATION_MARKER, sizeof(OTA_MIGRATION_MARKER)) == 0)
        return true;
  }
  return false;
}

bool ota_migration_available(void) {
  int capability = atomic_load(&s_capability);
  if (capability < 0) {
    capability = detect_bootloader() ? 1 : 0;
    atomic_store(&s_capability, capability);
  }
  return capability == 1;
}

static esp_err_t validate_layout(const ota_migration_plan_t *plan, uint32_t *out_address,
                                  ota_relocation_plan_t *out_relocation) {
  esp_err_t error = ESP_ERR_INVALID_ARG;
  esp_partition_info_t *old = NULL;
  int old_count = 0, new_count = 0;
  uint32_t flash_size = 0;
  if (plan == NULL || plan->table == NULL || plan->image_size == 0 || out_address == NULL)
    return error;
  if (!ota_migration_available())
    return ESP_ERR_NOT_SUPPORTED;
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *selected = esp_ota_get_boot_partition();
  esp_ota_img_states_t state;
  if (running == NULL || selected == NULL || selected->address != running->address)
    return ESP_ERR_INVALID_STATE;
  esp_err_t state_error = esp_ota_get_state_partition(running, &state);
  if (state_error != ESP_ERR_NOT_FOUND && (state_error != ESP_OK || state != ESP_OTA_IMG_VALID))
    return ESP_ERR_INVALID_STATE;
  old = heap_caps_malloc(OTA_MIGRATION_TABLE_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (old == NULL) {
    ESP_LOGE(TAG, "Cannot allocate layout validation buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  error = read_flash(OTA_RECOVERY_TABLE, old, OTA_MIGRATION_TABLE_SIZE);
  if (error == ESP_OK) error = esp_flash_get_size(NULL, &flash_size);
  if (error == ESP_OK) error = esp_partition_table_verify(old, true, &old_count);
  if (error == ESP_OK) error = esp_partition_table_verify(plan->table, true, &new_count);
  if (error != ESP_OK)
    goto cleanup;
  esp_image_metadata_t running_image = {0};
  esp_partition_pos_t position = {.offset = running->address, .size = running->size};
  error = esp_image_verify(ESP_IMAGE_VERIFY, &position, &running_image);
  if (error != ESP_OK)
    goto cleanup;
  error = ESP_ERR_NOT_SUPPORTED;
  const esp_partition_info_t *next = plan->table;
  uint32_t address = 0;
  for (int i = 0; i < new_count; i++)
    if (next[i].type == PART_TYPE_APP && next[i].subtype != running->subtype &&
        plan->image_size <= next[i].pos.size)
      address = next[i].pos.offset;
  if (address == 0)
    goto cleanup;
  ota_relocation_layout_t layout = {
      .old_table = (const ota_relocation_partition_t *)old,
      .new_table = (const ota_relocation_partition_t *)plan->table,
      .old_count = old_count, .new_count = new_count, .flash_size = flash_size,
      .fallback_address = running->address,
      .fallback_size = (running_image.image_len + OTA_RECOVERY_SECTOR - 1) & ~(OTA_RECOVERY_SECTOR - 1),
      .candidate_address = address,
      .candidate_size = (plan->image_size + OTA_RECOVERY_SECTOR - 1) & ~(OTA_RECOVERY_SECTOR - 1)};
  error = ota_relocation_build(&layout, out_relocation);
  if (error == ESP_OK)
    *out_address = address;
cleanup:
  free(old);
  return error;
}

esp_err_t ota_migration_validate(const ota_migration_plan_t *plan, uint32_t *out_address) {
  ota_relocation_plan_t *relocation = heap_caps_malloc(sizeof(*relocation), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (relocation == NULL) {
    ESP_LOGE(TAG, "Cannot allocate relocation planner");
    return ESP_ERR_NO_MEM;
  }
  esp_err_t error = validate_layout(plan, out_address, relocation);
  free(relocation);
  return error;
}

static esp_err_t snapshot(uint32_t from, uint32_t to, uint32_t size,
                          uint32_t *out_crc) {
  uint32_t buffer[OTA_RECOVERY_CHUNK / sizeof(uint32_t)];
  *out_crc = MIGRATION_CRC_INITIAL;
  for (uint32_t offset = 0; offset < size; offset += sizeof(buffer)) {
    esp_err_t error = read_flash(from + offset, buffer, sizeof(buffer));
    if (error == ESP_OK)
      error = write_flash(to + offset, buffer, sizeof(buffer));
    if (error != ESP_OK)
      return error;
    *out_crc = ota_recovery_crc(*out_crc, buffer, sizeof(buffer));
  }
  return ESP_OK;
}

esp_err_t ota_migration_begin(const ota_migration_plan_t *plan) {
  if (!lock())
    return ESP_ERR_TIMEOUT;
  uint8_t *buffer = NULL;
  uint32_t address = 0;
  ota_relocation_plan_t *relocation = NULL;
  ota_relocation_workspace_t *workspace = NULL;
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (s_status.active)
    goto cleanup;
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  error = ota_recovery_inspect(&IO, &descriptor, &state);
  if (error != ESP_OK)
    goto cleanup;
  if (state == OTA_RECOVERY_PREPARED || state == OTA_RECOVERY_PENDING || state == OTA_RECOVERY_TESTING) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  relocation = heap_caps_malloc(sizeof(*relocation), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  workspace = heap_caps_malloc(sizeof(*workspace), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (relocation == NULL || workspace == NULL) {
    ESP_LOGE(TAG, "Cannot allocate data relocation workspace");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  workspace->yield = yield_relocation;
  error = validate_layout(plan, &address, relocation);
  if (error == ESP_OK)
    error = ota_relocation_measure(&IO, relocation, workspace);
  if (error != ESP_OK)
    goto cleanup;
  buffer = heap_caps_malloc(MIGRATION_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate migration journal buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  /* Invalidate the old journal before erasing any of its snapshots. */
  error = erase_flash(OTA_RECOVERY_DESCRIPTOR, OTA_RECOVERY_SECTOR);
  if (error == ESP_OK)
    error = erase_flash(OTA_RECOVERY_BASE, OTA_RECOVERY_DESCRIPTOR - OTA_RECOVERY_BASE);
  if (error == ESP_OK)
    error = erase_flash(OTA_RECOVERY_ARMED, OTA_RECOVERY_BASE + OTA_RECOVERY_SIZE - OTA_RECOVERY_ARMED);
  if (error != ESP_OK)
    goto cleanup;
  memset(&descriptor, 0, sizeof(descriptor));
  descriptor.magic = OTA_RECOVERY_MAGIC;
  descriptor.revision = OTA_RECOVERY_REVISION;
  descriptor.candidate_address = address;
  descriptor.candidate_size = plan->image_size;
  descriptor.fallback_address = esp_ota_get_running_partition()->address;
  descriptor.old_otadata = relocation->old_otadata;
  descriptor.new_otadata = relocation->new_otadata;
  descriptor.relocation_crc = relocation->move_count ? relocation->crc : 0;
  error = snapshot(OTA_RECOVERY_TABLE, OTA_RECOVERY_OLD_TABLE, OTA_RECOVERY_SECTOR,
                   &descriptor.snapshot_crc[0]);
  /* Explicitly select the verified fallback, including factory boots with erased OTA data. */
  memset(buffer, UINT8_MAX, MIGRATION_BUFFER_SIZE);
  esp_ota_select_entry_t fallback;
  memset(&fallback, UINT8_MAX, sizeof(fallback));
  fallback.ota_seq = esp_ota_get_running_partition()->subtype - MIGRATION_SUBTYPE_MIN + 1;
  fallback.ota_state = ESP_OTA_IMG_VALID;
  fallback.crc = bootloader_common_ota_select_crc(&fallback);
  memcpy(buffer, &fallback, sizeof(fallback));
  descriptor.snapshot_crc[1] = ota_recovery_crc(MIGRATION_CRC_INITIAL, buffer, MIGRATION_BUFFER_SIZE);
  if (error == ESP_OK)
    error = write_flash(OTA_RECOVERY_OLD_OTA, buffer, MIGRATION_BUFFER_SIZE);
  memset(buffer, UINT8_MAX, MIGRATION_BUFFER_SIZE);
  descriptor.snapshot_crc[1] = ota_recovery_crc(descriptor.snapshot_crc[1], buffer, MIGRATION_BUFFER_SIZE);
  if (error == ESP_OK)
    error = write_flash(OTA_RECOVERY_OLD_OTA + MIGRATION_BUFFER_SIZE, buffer, MIGRATION_BUFFER_SIZE);
  memset(buffer, UINT8_MAX, MIGRATION_BUFFER_SIZE);
  memcpy(buffer, plan->table, OTA_MIGRATION_TABLE_SIZE);
  descriptor.snapshot_crc[2] = ota_recovery_crc(MIGRATION_CRC_INITIAL, buffer, MIGRATION_BUFFER_SIZE);
  if (error == ESP_OK)
    error = write_flash(OTA_RECOVERY_NEW_TABLE, buffer, MIGRATION_BUFFER_SIZE);
  memset(buffer, UINT8_MAX, MIGRATION_BUFFER_SIZE);
  esp_ota_select_entry_t selection;
  memset(&selection, UINT8_MAX, sizeof(selection));
  const esp_partition_info_t *entries = plan->table;
  for (size_t i = 0; i < OTA_MIGRATION_TABLE_SIZE / sizeof(*entries); i++)
    if (entries[i].magic == ESP_PARTITION_MAGIC && entries[i].type == PART_TYPE_APP &&
        entries[i].pos.offset == address)
      selection.ota_seq = entries[i].subtype - MIGRATION_SUBTYPE_MIN + 1;
  selection.ota_state = ESP_OTA_IMG_NEW;
  selection.crc = bootloader_common_ota_select_crc(&selection);
  memcpy(buffer, &selection, sizeof(selection));
  descriptor.snapshot_crc[3] = ota_recovery_crc(MIGRATION_CRC_INITIAL, buffer, MIGRATION_BUFFER_SIZE);
  if (error == ESP_OK)
    error = write_flash(OTA_RECOVERY_NEW_OTA, buffer, MIGRATION_BUFFER_SIZE);
  memset(buffer, UINT8_MAX, MIGRATION_BUFFER_SIZE);
  descriptor.snapshot_crc[3] = ota_recovery_crc(descriptor.snapshot_crc[3], buffer, MIGRATION_BUFFER_SIZE);
  if (error == ESP_OK)
    error = write_flash(OTA_RECOVERY_NEW_OTA + MIGRATION_BUFFER_SIZE, buffer, MIGRATION_BUFFER_SIZE);
  if (error == ESP_OK && descriptor.relocation_crc != 0)
    error = write_flash(OTA_RECOVERY_DATA_PLAN, relocation, sizeof(*relocation));
  descriptor.crc = ota_recovery_crc(MIGRATION_CRC_INITIAL, &descriptor,
                                    offsetof(ota_recovery_descriptor_t, crc));
  if (error == ESP_OK)
    error = ota_recovery_seal(&IO, &descriptor);
  if (error == ESP_OK) {
    s_status = (ota_migration_status_t){.active = true, .address = address, .size = plan->image_size};
    memcpy(s_sha, plan->image_sha, sizeof(s_sha));
  }
cleanup:
  free(buffer);
  free(relocation);
  free(workspace);
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t ota_migration_write(uint32_t offset, const void *data, size_t size) {
  if (data == NULL || size == 0 || size > OTA_RECOVERY_SECTOR)
    return ESP_ERR_INVALID_ARG;
  if (!lock())
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (!s_status.active || offset != s_status.written || size > s_status.size - offset ||
      offset % OTA_RECOVERY_SECTOR != 0 || (size != OTA_RECOVERY_SECTOR && offset + size != s_status.size))
    goto cleanup;
  error = erase_flash(s_status.address + offset, OTA_RECOVERY_SECTOR);
  if (error == ESP_OK)
    error = write_flash(s_status.address + offset, data, size);
  if (error == ESP_OK)
    s_status.written += size;
cleanup:
  xSemaphoreGive(s_mutex);
  return error;
}

esp_err_t ota_migration_finish(void) {
  if (!lock())
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_ERR_INVALID_STATE;
  uint8_t *buffer = NULL;
  psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
  if (!s_status.active || s_status.written != s_status.size)
    goto cleanup;
  buffer = heap_caps_malloc(MIGRATION_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate migration verification buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  error = ESP_FAIL;
  if (psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS)
    goto cleanup;
  for (uint32_t offset = 0; offset < s_status.size; offset += MIGRATION_BUFFER_SIZE) {
    uint32_t count = s_status.size - offset;
    if (count > MIGRATION_BUFFER_SIZE) count = MIGRATION_BUFFER_SIZE;
    error = read_flash(s_status.address + offset, buffer, count);
    if (error != ESP_OK)
      goto cleanup;
    if (psa_hash_update(&hash, buffer, count) != PSA_SUCCESS) {
      error = ESP_FAIL;
      goto cleanup;
    }
    vTaskDelay(1);
  }
  uint8_t digest[OTA_MIGRATION_HASH_SIZE];
  size_t length = 0;
  error = ESP_ERR_INVALID_CRC;
  if (psa_hash_finish(&hash, digest, sizeof(digest), &length) != PSA_SUCCESS ||
      length != sizeof(digest) || memcmp(digest, s_sha, sizeof(digest)) != 0)
    goto cleanup;
  esp_image_metadata_t metadata = {0};
  esp_partition_pos_t position = {.offset = s_status.address, .size = s_status.size};
  error = esp_image_verify(ESP_IMAGE_VERIFY, &position, &metadata);
  if (error == ESP_OK)
    error = ota_recovery_arm(&IO);
  if (error == ESP_OK)
    s_status.active = false;
cleanup:
  psa_hash_abort(&hash);
  free(buffer);
  xSemaphoreGive(s_mutex);
  return error;
}

void ota_migration_get(ota_migration_status_t *out_status) {
  if (out_status == NULL)
    return;
  memset(out_status, 0, sizeof(*out_status));
  if (lock()) {
    *out_status = s_status;
    xSemaphoreGive(s_mutex);
  }
}

esp_err_t ota_migration_startup(void) {
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  esp_err_t error = ota_recovery_inspect(&IO, &descriptor, &state);
  if (error != ESP_OK || state == OTA_RECOVERY_IDLE || state == OTA_RECOVERY_ACCEPTED ||
      state == OTA_RECOVERY_PREPARED)
    return error;
  const esp_partition_t *running = esp_ota_get_running_partition();
  if (running == NULL || (state == OTA_RECOVERY_TESTING && running->address != descriptor.candidate_address) ||
      (state == OTA_RECOVERY_PENDING && running->address != descriptor.fallback_address))
    return ESP_ERR_INVALID_STATE;
  if (descriptor.relocation_crc == 0)
    return ESP_OK;
  bool is_staged = false, is_restored = false;
  error = ota_recovery_data_ready(&IO, OTA_RECOVERY_DATA_STAGED, &is_staged);
  if (error != ESP_OK || (state == OTA_RECOVERY_RESTORED && !is_staged))
    return error;
  ota_relocation_plan_t *plan = heap_caps_malloc(sizeof(*plan), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  ota_relocation_workspace_t *workspace = heap_caps_malloc(sizeof(*workspace), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (plan == NULL || workspace == NULL) {
    ESP_LOGE(TAG, "Cannot allocate early data recovery buffers");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  workspace->yield = yield_relocation;
  error = read_flash(OTA_RECOVERY_DATA_PLAN, plan, sizeof(*plan));
  if (error != ESP_OK)
    goto cleanup;
  if (plan->magic != OTA_RELOCATION_MAGIC || plan->move_count > OTA_RELOCATION_MOVES ||
      plan->extent_count > OTA_RELOCATION_EXTENTS || plan->crc != descriptor.relocation_crc ||
      plan->crc != ota_recovery_crc(MIGRATION_CRC_INITIAL, plan, offsetof(ota_relocation_plan_t, crc))) {
    error = ESP_ERR_INVALID_CRC;
    goto cleanup;
  }
  if (state == OTA_RECOVERY_PENDING) {
    ESP_LOGW(TAG, "Offline recovery: snapshotting data before layout activation");
    error = ota_relocation_stage(&IO, plan, workspace);
    if (error != ESP_OK) {
      ESP_LOGE(TAG, "Data snapshot failed: %s; restoring previous layout", esp_err_to_name(error));
      esp_err_t abort_error = ota_recovery_abort(&IO);
      if (abort_error != ESP_OK)
        error = abort_error;
    }
    free(plan);
    free(workspace);
    esp_restart();
    return ESP_FAIL;
  }
  if (state == OTA_RECOVERY_TESTING) {
    ESP_LOGW(TAG, "Offline recovery: applying preserved partition data");
    error = is_staged ? ota_relocation_apply(&IO, plan, workspace, false) : ESP_ERR_INVALID_STATE;
  } else if (state == OTA_RECOVERY_RESTORED && is_staged) {
    error = ota_recovery_data_ready(&IO, OTA_RECOVERY_DATA_RESTORED, &is_restored);
    if (error == ESP_OK && !is_restored) {
      ESP_LOGW(TAG, "Offline recovery: restoring original partition data");
      error = ota_relocation_apply(&IO, plan, workspace, true);
    }
  }
cleanup:
  if (error != ESP_OK && state == OTA_RECOVERY_PENDING) {
    esp_err_t abort_error = ota_recovery_abort(&IO);
    if (abort_error != ESP_OK)
      error = abort_error;
  }
  free(plan);
  free(workspace);
  return error;
}

esp_err_t ota_migration_confirm(void) {
  const esp_partition_t *running = esp_ota_get_running_partition();
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  esp_err_t error = ota_recovery_inspect(&IO, &descriptor, &state);
  if (error != ESP_OK || running == NULL)
    return error != ESP_OK ? error : ESP_ERR_INVALID_STATE;
  if (state == OTA_RECOVERY_TESTING && descriptor.relocation_crc != 0) {
    bool is_applied = false;
    error = ota_recovery_data_ready(&IO, OTA_RECOVERY_DATA_APPLIED, &is_applied);
    if (error != ESP_OK || !is_applied)
      return error != ESP_OK ? error : ESP_ERR_INVALID_STATE;
  }
  return ota_recovery_confirm(&IO, running->address);
}

esp_err_t ota_migration_recovery_state(ota_recovery_state_t *out_state) {
  ota_recovery_descriptor_t descriptor;
  return ota_recovery_inspect(&IO, &descriptor, out_state);
}
