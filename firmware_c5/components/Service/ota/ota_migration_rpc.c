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

#include "ota_migration_rpc.h"

#include <stdlib.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ota_http.h"
#include "ota_migration.h"
#include "ota_service.h"
#include "sys_prio.h"

#define MIGRATION_RPC_STACK     8192U
#define MIGRATION_RPC_POLL_MS   10U
#define MIGRATION_RPC_STALL_US  30000000LL
#define MIGRATION_RPC_REBOOT_MS 1000U

static const char *TAG = "OTA_MIGRATION_RPC";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_is_active;
static bool s_is_commit;
static uint8_t *s_buffer;
static uint32_t s_block_size;
static uint32_t s_table_size;
static int64_t s_last_activity;
static spi_migration_begin_t s_request;
static spi_migration_status_t s_status;

bool ota_migration_rpc_is_active(void) {
  portENTER_CRITICAL(&s_lock);
  bool active = s_is_active || s_status.state == SPI_MIGRATION_STATE_DONE ||
                s_status.state == SPI_MIGRATION_STATE_ERROR;
  portEXIT_CRITICAL(&s_lock);
  return active;
}

static void worker(void *unused) {
  (void)unused;
  esp_err_t error = ESP_OK;
  bool is_prepared = false;
  while (error == ESP_OK) {
    portENTER_CRITICAL(&s_lock);
    uint32_t count = s_block_size;
    uint32_t table_size = s_table_size;
    uint32_t written = s_status.written;
    bool commit = s_is_commit;
    int64_t last_activity = s_last_activity;
    portEXIT_CRITICAL(&s_lock);
    if (!is_prepared && table_size == OTA_MIGRATION_TABLE_SIZE) {
      ota_migration_plan_t plan = {.table = s_buffer, .image_size = s_request.size};
      memcpy(plan.image_sha, s_request.sha256, sizeof(plan.image_sha));
      error = ota_migration_begin(&plan);
      is_prepared = error == ESP_OK;
      portENTER_CRITICAL(&s_lock);
      s_status.received = 0;
      s_status.state = SPI_MIGRATION_STATE_IMAGE;
      portEXIT_CRITICAL(&s_lock);
    } else if (is_prepared && count != 0 &&
               (count == OTA_RECOVERY_SECTOR || written + count == s_request.size)) {
      error = ota_migration_write(written, s_buffer + OTA_MIGRATION_TABLE_SIZE, count);
      portENTER_CRITICAL(&s_lock);
      if (error == ESP_OK)
        s_status.written += count;
      s_block_size = 0;
      s_status.state = SPI_MIGRATION_STATE_IMAGE;
      portEXIT_CRITICAL(&s_lock);
    } else if (commit) {
      error = ota_migration_finish();
      break;
    } else if (esp_timer_get_time() - last_activity > MIGRATION_RPC_STALL_US) {
      error = ESP_ERR_TIMEOUT;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(MIGRATION_RPC_POLL_MS));
  }
  portENTER_CRITICAL(&s_lock);
  uint8_t *buffer = s_buffer;
  s_buffer = NULL;
  s_status.error = error;
  s_status.state = error == ESP_OK ? SPI_MIGRATION_STATE_DONE : SPI_MIGRATION_STATE_ERROR;
  s_is_active = false;
  portEXIT_CRITICAL(&s_lock);
  free(buffer);
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Verified migration armed; rebooting C5");
    vTaskDelay(pdMS_TO_TICKS(MIGRATION_RPC_REBOOT_MS));
    esp_restart();
  } else {
    ESP_LOGE(
        TAG, "Migration stopped: %s; restart restores previous layout", esp_err_to_name(error));
  }
  vTaskDelete(NULL);
}

uint8_t ota_migration_rpc_dispatch(
    spi_id_t command, const uint8_t *data, uint8_t length, uint8_t *out_data, uint8_t *out_length) {
  *out_length = 0;
  if (command == SPI_ID_SYSTEM_MIGRATION_INFO) {
    spi_migration_info_t info = {0};
    uint32_t flash_size = 0;
    if (length != 0 || esp_flash_get_size(NULL, &flash_size) != ESP_OK)
      return SPI_STATUS_ERROR;
    info.flash_size = flash_size;
    info.revision = ota_migration_available() ? OTA_RECOVERY_REVISION : 0;
    ota_recovery_state_t state;
    if (ota_migration_recovery_state(&state) != ESP_OK)
      return SPI_STATUS_ERROR;
    info.recovery_state = state;
    memcpy(out_data, &info, sizeof(info));
    *out_length = sizeof(info);
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_SYSTEM_FLASH_READ) {
    spi_http_read_t request;
    uint32_t flash_size = 0;
    if (length != sizeof(request) || !ota_migration_available())
      return SPI_STATUS_INVALID_ARG;
    memcpy(&request, data, sizeof(request));
    spi_http_reply_t reply = {.token = request.token, .offset = request.offset};
    if (esp_flash_get_size(NULL, &flash_size) != ESP_OK || request.offset >= flash_size)
      return SPI_STATUS_INVALID_ARG;
    reply.total = flash_size;
    reply.length = flash_size - request.offset < SPI_HTTP_DATA_SIZE ? flash_size - request.offset
                                                                    : SPI_HTTP_DATA_SIZE;
    reply.error = esp_flash_read(NULL, reply.data, request.offset, reply.length);
    memcpy(out_data, &reply, sizeof(reply));
    *out_length = sizeof(reply);
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_SYSTEM_MIGRATION_BEGIN) {
    spi_migration_begin_t request;
    if (length != sizeof(request))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&request, data, sizeof(request));
    if (request.token == 0 || request.size == 0 || !ota_migration_available())
      return SPI_STATUS_INVALID_ARG;
    portENTER_CRITICAL(&s_lock);
    bool active = s_is_active || s_status.state == SPI_MIGRATION_STATE_DONE ||
                  s_status.state == SPI_MIGRATION_STATE_ERROR;
    bool same = active && memcmp(&request, &s_request, sizeof(request)) == 0;
    portEXIT_CRITICAL(&s_lock);
    if (active)
      return same ? SPI_STATUS_OK : SPI_STATUS_BUSY;
    spi_ota_status_t ota;
    ota_service_get_status(&ota);
    if (ota_http_is_active() || ota.state == SPI_OTA_STATE_ERASING ||
        ota.state == SPI_OTA_STATE_READY || ota.state == SPI_OTA_STATE_RECEIVING)
      return SPI_STATUS_BUSY;
    uint8_t *buffer = heap_caps_malloc(OTA_MIGRATION_TABLE_SIZE + OTA_RECOVERY_SECTOR,
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buffer == NULL) {
      ESP_LOGE(TAG, "Cannot allocate migration transfer window");
      return SPI_STATUS_ERROR;
    }
    portENTER_CRITICAL(&s_lock);
    s_buffer = buffer;
    s_request = request;
    s_status = (spi_migration_status_t){.token = request.token, .state = SPI_MIGRATION_STATE_TABLE};
    s_is_active = true;
    s_is_commit = false;
    s_block_size = s_table_size = 0;
    s_last_activity = esp_timer_get_time();
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCore(worker,
                                "ota_migrate",
                                MIGRATION_RPC_STACK,
                                NULL,
                                SYS_PRIO_SERVICE_LO,
                                NULL,
                                SYS_CORE_MAIN) != pdPASS) {
      ESP_LOGE(TAG, "Cannot start migration worker");
      portENTER_CRITICAL(&s_lock);
      s_buffer = NULL;
      s_is_active = false;
      portEXIT_CRITICAL(&s_lock);
      free(buffer);
      return SPI_STATUS_ERROR;
    }
    return SPI_STATUS_OK;
  }
  spi_http_read_t request;
  if (command == SPI_ID_SYSTEM_MIGRATION_STATUS || command == SPI_ID_SYSTEM_MIGRATION_COMMIT) {
    if (length != sizeof(request))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&request, data, sizeof(request));
    portENTER_CRITICAL(&s_lock);
    if (request.token != s_status.token) {
      portEXIT_CRITICAL(&s_lock);
      return SPI_STATUS_INVALID_ARG;
    }
    if (command == SPI_ID_SYSTEM_MIGRATION_COMMIT) {
      if (!s_is_active || s_status.written != s_request.size) {
        portEXIT_CRITICAL(&s_lock);
        return SPI_STATUS_BUSY;
      }
      s_is_commit = true;
      s_status.state = SPI_MIGRATION_STATE_BUSY;
    }
    s_last_activity = esp_timer_get_time();
    memcpy(out_data, &s_status, sizeof(s_status));
    *out_length = sizeof(s_status);
    portEXIT_CRITICAL(&s_lock);
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_SYSTEM_MIGRATION_DATA || length != sizeof(spi_migration_data_t))
    return SPI_STATUS_INVALID_ARG;
  spi_migration_data_t chunk;
  memcpy(&chunk, data, sizeof(chunk));
  portENTER_CRITICAL(&s_lock);
  uint8_t result = SPI_STATUS_INVALID_ARG;
  if (!s_is_active || chunk.token != s_status.token || chunk.length == 0 ||
      chunk.length > SPI_HTTP_DATA_SIZE)
    goto unlock;
  s_last_activity = esp_timer_get_time();
  if (chunk.phase == SPI_MIGRATION_TABLE) {
    if (chunk.offset < s_table_size && chunk.offset + chunk.length <= s_table_size) {
      result = SPI_STATUS_OK;
    } else if (s_status.state == SPI_MIGRATION_STATE_TABLE && chunk.offset == s_table_size &&
               chunk.length <= OTA_MIGRATION_TABLE_SIZE - s_table_size) {
      memcpy(s_buffer + chunk.offset, chunk.data, chunk.length);
      s_table_size += chunk.length;
      s_status.received = s_table_size;
      if (s_table_size == OTA_MIGRATION_TABLE_SIZE)
        s_status.state = SPI_MIGRATION_STATE_BUSY;
      result = SPI_STATUS_OK;
    }
  } else if (chunk.phase == SPI_MIGRATION_IMAGE) {
    if (chunk.offset < s_status.received && chunk.offset + chunk.length <= s_status.received) {
      result = SPI_STATUS_OK;
    } else if (s_status.state == SPI_MIGRATION_STATE_BUSY) {
      result = SPI_STATUS_BUSY;
    } else if (s_status.state == SPI_MIGRATION_STATE_IMAGE && chunk.offset == s_status.received &&
               chunk.length <= s_request.size - s_status.received &&
               chunk.length <= OTA_RECOVERY_SECTOR - s_block_size) {
      memcpy(s_buffer + OTA_MIGRATION_TABLE_SIZE + s_block_size, chunk.data, chunk.length);
      s_block_size += chunk.length;
      s_status.received += chunk.length;
      if (s_block_size == OTA_RECOVERY_SECTOR || s_status.received == s_request.size)
        s_status.state = SPI_MIGRATION_STATE_BUSY;
      result = SPI_STATUS_OK;
    }
  }
unlock:
  portEXIT_CRITICAL(&s_lock);
  return result;
}
