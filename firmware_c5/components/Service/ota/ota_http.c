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

#include "ota_http.h"
#include "ota_migration_rpc.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_flash.h"
#include "esp_flash_partitions.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "firmware_crypto.h"
#include "ota_version.h"
#include "ota_service.h"
#include "sys_prio.h"

#define HTTP_BUFFER_SIZE 4096
#define HTTP_TASK_STACK  6144
#define HTTP_TIMEOUT_MS  5000
#define HTTP_IDLE_US     30000000LL
#define HTTP_POLL_MS     10
#define HTTP_MAX_BYTES   (6 * 1024 * 1024)
#define HTTP_STATUS_OK   200

static const char *TAG = "OTA_HTTP";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_is_active;
static bool s_is_cancelled;
static bool s_is_done;
static int64_t s_last_request;
static spi_http_begin_t s_request;
static uint8_t *s_buffer;
static uint32_t s_base;
static uint32_t s_total;
static uint32_t s_length;
static esp_err_t s_error;

bool ota_http_is_active(void) {
  portENTER_CRITICAL(&s_lock);
  bool active = s_is_active;
  portEXIT_CRITICAL(&s_lock);
  return active;
}

static bool cancelled(void) {
  portENTER_CRITICAL(&s_lock);
  bool stop = s_is_cancelled || esp_timer_get_time() - s_last_request > HTTP_IDLE_US;
  portEXIT_CRITICAL(&s_lock);
  return stop;
}

static void download(void *argument) {
  (void)argument;
  esp_err_t error = ESP_ERR_NO_MEM;
  esp_http_client_handle_t client = NULL;
  uint8_t *buffer = heap_caps_malloc(HTTP_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate download buffer");
    goto finished;
  }
  esp_http_client_config_t config = {
      .url = s_request.url,
      .timeout_ms = HTTP_TIMEOUT_MS,
      .disable_auto_redirect = true,
      .crt_bundle_attach = esp_crt_bundle_attach,
      .buffer_size = HTTP_BUFFER_SIZE,
  };
  client = esp_http_client_init(&config);
  if (client == NULL)
    goto finished;
  error = esp_http_client_open(client, 0);
  if (error != ESP_OK)
    goto finished;
  int64_t total = esp_http_client_fetch_headers(client);
  if (esp_http_client_get_status_code(client) != HTTP_STATUS_OK || total <= 0 ||
      total > s_request.limit) {
    error = ESP_ERR_INVALID_SIZE;
    goto finished;
  }
  portENTER_CRITICAL(&s_lock);
  s_total = total;
  s_buffer = buffer;
  portEXIT_CRITICAL(&s_lock);
  uint32_t received = 0;
  while (!cancelled() && received < total) {
    portENTER_CRITICAL(&s_lock);
    bool empty = s_length == 0;
    portEXIT_CRITICAL(&s_lock);
    if (!empty) {
      vTaskDelay(pdMS_TO_TICKS(HTTP_POLL_MS));
      continue;
    }
    int remaining = total - received;
    int count = esp_http_client_read(
        client, (char *)buffer, remaining < HTTP_BUFFER_SIZE ? remaining : HTTP_BUFFER_SIZE);
    if (count <= 0) {
      error = ESP_ERR_TIMEOUT;
      goto finished;
    }
    portENTER_CRITICAL(&s_lock);
    s_base = received;
    s_length = count;
    portEXIT_CRITICAL(&s_lock);
    received += count;
  }
  error = cancelled() ? ESP_ERR_INVALID_STATE : ESP_OK;
finished:
  if (client != NULL)
    esp_http_client_cleanup(client);
  portENTER_CRITICAL(&s_lock);
  s_error = error;
  s_is_done = true;
  portEXIT_CRITICAL(&s_lock);
  if (error != ESP_OK && !cancelled())
    ESP_LOGW(TAG, "Download failed: %s", esp_err_to_name(error));
  while (!cancelled())
    vTaskDelay(pdMS_TO_TICKS(HTTP_POLL_MS));
  portENTER_CRITICAL(&s_lock);
  s_buffer = NULL;
  s_length = 0;
  portEXIT_CRITICAL(&s_lock);
  free(buffer);
  portENTER_CRITICAL(&s_lock);
  s_is_active = false;
  portEXIT_CRITICAL(&s_lock);
  vTaskDelete(NULL);
}

static uint8_t update_info(uint8_t *out_data, uint8_t *out_length) {
  spi_update_info_t info = {.revision = SPI_HTTP_REVISION};
  const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
  if (slot == NULL)
    return SPI_STATUS_ERROR;
  uint8_t *table =
      heap_caps_malloc(ESP_PARTITION_TABLE_MAX_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (table == NULL) {
    ESP_LOGE(TAG, "Cannot allocate partition buffer");
    return SPI_STATUS_ERROR;
  }
  esp_err_t error =
      esp_flash_read(NULL, table, CONFIG_PARTITION_TABLE_OFFSET, ESP_PARTITION_TABLE_MAX_LEN);
  if (error == ESP_OK &&
      firmware_crypto_sha256((firmware_crypto_span_t){table, ESP_PARTITION_TABLE_MAX_LEN},
                             info.partition_sha256) != 0)
    error = ESP_FAIL;
  free(table);
  if (error != ESP_OK)
    return SPI_STATUS_ERROR;
  info.slot_size = slot->size;
  memcpy(info.elf_sha256, esp_app_get_description()->app_elf_sha256, sizeof(info.elf_sha256));
  esp_ota_img_states_t state;
  error = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state);
  if (error == ESP_ERR_NOT_FOUND) {
    const esp_partition_t *selected = esp_ota_get_boot_partition();
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (selected == NULL || running == NULL || selected->address != running->address)
      return SPI_STATUS_ERROR;
    state = ESP_OTA_IMG_VALID;
  } else if (error != ESP_OK) {
    return SPI_STATUS_ERROR;
  }
  info.boot_state = state;
  snprintf(info.version, sizeof(info.version), "%s", FIRMWARE_VERSION);
  memcpy(out_data, &info, sizeof(info));
  *out_length = sizeof(info);
  return SPI_STATUS_OK;
}

uint8_t ota_http_dispatch(
    spi_id_t command, const uint8_t *data, uint8_t length, uint8_t *out_data, uint8_t *out_length) {
  *out_length = 0;
  if (command == SPI_ID_SYSTEM_UPDATE_INFO)
    return length == 0 ? update_info(out_data, out_length) : SPI_STATUS_INVALID_ARG;
  if (command == SPI_ID_SYSTEM_HTTP_BEGIN) {
    if (ota_migration_rpc_is_active())
      return SPI_STATUS_BUSY;
    spi_http_begin_t request;
    if (length != sizeof(request))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&request, data, sizeof(request));
    if (request.token == 0 || request.limit == 0 || request.limit > HTTP_MAX_BYTES ||
        memchr(request.url, 0, sizeof(request.url)) == NULL ||
        (strncmp(request.url, "http://", 7) != 0 && strncmp(request.url, "https://", 8) != 0))
      return SPI_STATUS_INVALID_ARG;
    spi_ota_status_t ota;
    ota_service_get_status(&ota);
    if (ota.state == SPI_OTA_STATE_ERASING || ota.state == SPI_OTA_STATE_READY ||
        ota.state == SPI_OTA_STATE_RECEIVING)
      return SPI_STATUS_BUSY;
    portENTER_CRITICAL(&s_lock);
    if (s_is_active) {
      bool same = memcmp(&s_request, &request, sizeof(request)) == 0 && !s_is_cancelled;
      portEXIT_CRITICAL(&s_lock);
      return same ? SPI_STATUS_OK : SPI_STATUS_BUSY;
    }
    s_request = request;
    s_is_active = true;
    s_is_cancelled = s_is_done = false;
    s_base = s_total = s_length = 0;
    s_error = ESP_OK;
    s_last_request = esp_timer_get_time();
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCore(download,
                                "ota_http",
                                HTTP_TASK_STACK,
                                NULL,
                                SYS_PRIO_SERVICE_LO,
                                NULL,
                                SYS_CORE_MAIN) != pdPASS) {
      ESP_LOGE(TAG, "Cannot start HTTP worker");
      portENTER_CRITICAL(&s_lock);
      s_is_active = false;
      portEXIT_CRITICAL(&s_lock);
      return SPI_STATUS_ERROR;
    }
    return SPI_STATUS_OK;
  }
  spi_http_read_t request;
  if (length != sizeof(request))
    return SPI_STATUS_INVALID_ARG;
  memcpy(&request, data, sizeof(request));
  portENTER_CRITICAL(&s_lock);
  if (!s_is_active || request.token != s_request.token) {
    portEXIT_CRITICAL(&s_lock);
    return command == SPI_ID_SYSTEM_HTTP_CLOSE ? SPI_STATUS_OK : SPI_STATUS_INVALID_ARG;
  }
  s_last_request = esp_timer_get_time();
  if (command == SPI_ID_SYSTEM_HTTP_CLOSE) {
    s_is_cancelled = true;
    portEXIT_CRITICAL(&s_lock);
    return SPI_STATUS_OK;
  }
  spi_http_reply_t reply = {
      .token = request.token, .offset = request.offset, .total = s_total, .error = s_error};
  if (request.offset < s_base || request.offset > s_base + s_length) {
    portEXIT_CRITICAL(&s_lock);
    return SPI_STATUS_INVALID_ARG;
  }
  if (s_length != 0 && request.offset == s_base + s_length) {
    s_base += s_length;
    s_length = 0;
  }
  uint32_t available = s_base + s_length - request.offset;
  reply.length = available < SPI_HTTP_DATA_SIZE ? available : SPI_HTTP_DATA_SIZE;
  if (reply.length != 0)
    memcpy(reply.data, s_buffer + request.offset - s_base, reply.length);
  if (s_is_done && request.offset + reply.length == s_total)
    reply.flags = SPI_HTTP_FLAG_DONE;
  portEXIT_CRITICAL(&s_lock);
  memcpy(out_data, &reply, sizeof(reply));
  *out_length = sizeof(reply);
  return SPI_STATUS_OK;
}
