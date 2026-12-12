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

#include "host_link_storage.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_littlefs.h"

#include "spi_protocol.h"
#include "led_control.h"
#include "vfs_core.h"
#include "vfs_sdcard.h"

#define STORAGE_INFO_BYTES         58U
#define STORAGE_INFO_VERSION       1U
#define STORAGE_INFO_ERROR_OFFSET  2U
#define STORAGE_INFO_TOTAL_OFFSET  6U
#define STORAGE_INFO_USED_OFFSET   14U
#define STORAGE_INFO_NAME_OFFSET   22U
#define STORAGE_INFO_NAME_BYTES    24U
#define STORAGE_INFO_FS_OFFSET     46U
#define STORAGE_INFO_FS_BYTES      12U
#define STORAGE_MOUNT              "/sdcard"
#define STORAGE_FLASH_SELECTOR     1U
#define STORAGE_FLASH_BYTES        21U
#define STORAGE_FLASH_ERROR_OFFSET 1U
#define STORAGE_FLASH_TOTAL_OFFSET 5U
#define STORAGE_FLASH_USED_OFFSET  13U
#define STORAGE_ASSETS_LABEL       "assets"
#define STORAGE_EJECT_CONFIRM      1U

static const char *TAG = "HOST_STORAGE";

static uint8_t flash_info(uint8_t *out, uint16_t capacity, uint16_t *out_length);

uint8_t host_storage_handle(uint16_t command,
                            const uint8_t *payload,
                            uint16_t length,
                            uint8_t *out,
                            uint16_t capacity,
                            uint16_t *out_length) {
  (void)TAG;
  if (out_length == NULL || out == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_STORAGE_EJECT || command == SPI_ID_HOST_STORAGE_REMOUNT) {
    if (length != 1 || payload == NULL || payload[0] != STORAGE_EJECT_CONFIRM ||
        capacity < sizeof(int32_t))
      return SPI_STATUS_INVALID_ARG;
    bool is_remount = command == SPI_ID_HOST_STORAGE_REMOUNT;
    int32_t error = is_remount ? vfs_sdcard_remount() : vfs_sdcard_deinit();
    memcpy(out, &error, sizeof(error));
    *out_length = sizeof(error);
    if (error == ESP_OK) {
      ESP_LOGI(TAG, "SD card %s", is_remount ? "remounted" : "ejected");
      led_signal_info();
    } else {
      ESP_LOGW(TAG, "SD %s failed: %s", is_remount ? "remount" : "eject", esp_err_to_name(error));
      led_signal_warning();
    }
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_STORAGE_INFO)
    return SPI_STATUS_UNSUPPORTED;
  if (length == 1 && payload != NULL && payload[0] == STORAGE_FLASH_SELECTOR)
    return flash_info(out, capacity, out_length);
  if (length != 0 || capacity < STORAGE_INFO_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!vfs_sdcard_try_acquire())
    return SPI_STATUS_BUSY;
  memset(out, 0, STORAGE_INFO_BYTES);
  out[0] = STORAGE_INFO_VERSION;
  out[1] = vfs_sdcard_is_mounted();
  if (out[1]) {
    vfs_statvfs_t stats = {0};
    esp_err_t error = vfs_statvfs(STORAGE_MOUNT, &stats);
    if (error == ESP_OK && (stats.total_bytes == 0 || stats.used_bytes > stats.total_bytes))
      error = ESP_FAIL;
    int32_t wire_error = error;
    memcpy(out + STORAGE_INFO_ERROR_OFFSET, &wire_error, sizeof(wire_error));
    if (error == ESP_OK) {
      uint64_t total = stats.total_bytes;
      uint64_t used = stats.used_bytes;
      memcpy(out + STORAGE_INFO_TOTAL_OFFSET, &total, sizeof(total));
      memcpy(out + STORAGE_INFO_USED_OFFSET, &used, sizeof(used));
    }
    vfs_sdcard_get_name((char *)out + STORAGE_INFO_NAME_OFFSET, STORAGE_INFO_NAME_BYTES);
    snprintf(
        (char *)out + STORAGE_INFO_FS_OFFSET, STORAGE_INFO_FS_BYTES, "%s", vfs_sdcard_fs_type());
  }
  vfs_sdcard_release();
  *out_length = STORAGE_INFO_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t flash_info(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (capacity < STORAGE_FLASH_BYTES)
    return SPI_STATUS_INVALID_ARG;
  size_t total = 0, used = 0;
  esp_err_t error = esp_littlefs_info(STORAGE_ASSETS_LABEL, &total, &used);
  if (error == ESP_OK && (total == 0 || used > total))
    error = ESP_FAIL;
  memset(out, 0, STORAGE_FLASH_BYTES);
  out[0] = STORAGE_INFO_VERSION;
  int32_t wire_error = error;
  memcpy(out + STORAGE_FLASH_ERROR_OFFSET, &wire_error, sizeof(wire_error));
  if (error == ESP_OK) {
    uint64_t wire_total = total, wire_used = used;
    memcpy(out + STORAGE_FLASH_TOTAL_OFFSET, &wire_total, sizeof(wire_total));
    memcpy(out + STORAGE_FLASH_USED_OFFSET, &wire_used, sizeof(wire_used));
  }
  *out_length = STORAGE_FLASH_BYTES;
  return SPI_STATUS_OK;
}
