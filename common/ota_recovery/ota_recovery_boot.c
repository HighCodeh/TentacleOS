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

#include "ota_recovery.h"
#include "ota_migration.h"

#include "bootloader_flash_priv.h"
#include "bootloader_utility.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define RECOVERY_APP_ALIGNMENT 0x10000U
#if CONFIG_IDF_TARGET_ESP32P4
#define RECOVERY_FLASH_SIZE 0x1000000U
#else
#define RECOVERY_FLASH_SIZE 0x800000U
#endif

static const char *TAG = "OTA_RECOVERY_BOOT";

static esp_err_t read_flash(uint32_t address, void *out, size_t length) {
  return bootloader_flash_read(address, out, length, false);
}
static esp_err_t write_flash(uint32_t address, const void *data, size_t length) {
  return bootloader_flash_write(address, (void *)data, length, false);
}
static esp_err_t erase_flash(uint32_t address, size_t length) {
  return bootloader_flash_erase_range(address, length);
}
static const ota_recovery_io_t IO = {read_flash, write_flash, erase_flash};

void bootloader_hooks_include(void) {}

void bootloader_after_init(void) {
#if CONFIG_SECURE_BOOT || CONFIG_SECURE_FLASH_ENC_ENABLED
  return;
#endif
  if (CONFIG_PARTITION_TABLE_OFFSET != OTA_RECOVERY_TABLE)
    return;
  ota_recovery_descriptor_t descriptor;
  ota_recovery_state_t state;
  esp_err_t error = ota_recovery_inspect(&IO, &descriptor, &state);
  if (error == ESP_OK && state != OTA_RECOVERY_IDLE)
    ESP_LOGW(TAG, "%s state=%d", OTA_MIGRATION_MARKER, (int)state);
  if (error == ESP_OK && state == OTA_RECOVERY_PENDING) {
    esp_image_metadata_t metadata = {0};
    esp_partition_pos_t position = {.offset = descriptor.candidate_address,
                                    .size = descriptor.candidate_size};
    if (position.offset < OTA_RECOVERY_BASE + OTA_RECOVERY_SIZE ||
        position.offset % RECOVERY_APP_ALIGNMENT != 0 || position.size == 0 ||
        (uint64_t)position.offset + position.size > RECOVERY_FLASH_SIZE ||
        esp_image_verify(ESP_IMAGE_VERIFY, &position, &metadata) != ESP_OK) {
      ESP_LOGE(TAG, "Invalid migration image; restoring previous layout");
      error = ota_recovery_abort(&IO);
    }
  }
  if (error == ESP_OK)
    error = ota_recovery_boot(&IO);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Recovery metadata failed: %d; refusing application boot", error);
    bootloader_reset();
  }
}
