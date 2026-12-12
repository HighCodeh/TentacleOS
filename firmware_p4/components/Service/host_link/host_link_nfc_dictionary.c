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

#include "host_link_nfc_dictionary.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link.h"
#include "led_control.h"
#include "mf_key_dict.h"
#include "power_manager.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "vfs_sdcard.h"

#define DICT_KEY_BYTES    6U
#define DICT_STACK_BYTES  6144U
#define DICT_TICKET_BYTES 4U
#define DICT_STATUS_BYTES 12U
#define DICT_PAGE_HEADER  8U
#define DICT_PAGE_KEYS    16U
#define DICT_RETRY_MS     100U
#define DICT_COUNT_OFFSET 6U
#define DICT_ERROR_OFFSET 8U

static const char *TAG = "HOST_NFC_DICT";
static atomic_bool s_owned, s_busy, s_cancel;
static uint32_t s_ticket;
static uint8_t *s_keys;
static uint8_t s_key[DICT_KEY_BYTES];
static uint16_t s_count;
static esp_err_t s_error;
static bool s_add, s_duplicate, s_loaded;

bool host_nfc_dictionary_is_active(void) {
  return atomic_load(&s_owned);
}

void host_nfc_dictionary_stop(void) {
  atomic_store(&s_cancel, true);
  if (atomic_load(&s_busy))
    return;
  free(s_keys);
  s_keys = NULL;
  s_count = 0;
  memset(s_key, 0, sizeof(s_key));
  atomic_store(&s_owned, false);
}

static void worker(void *context) {
  (void)context;
  bool has_lease = false, has_storage = false;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  has_lease = true;
  if (!vfs_sdcard_try_acquire()) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  has_storage = true;
  if (atomic_load(&s_cancel)) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  if (s_add) {
    s_duplicate = mf_key_dict_contains(s_key);
    if (mf_key_dict_add(s_key) != HB_NFC_OK) {
      error = ESP_FAIL;
      goto cleanup;
    }
  } else {
    mf_key_dict_init();
  }
  int count = mf_key_dict_count();
  if (count < 0 || count > MF_KEY_DICT_MAX_KEYS) {
    error = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }
  for (int index = 0; index < count; index++)
    mf_key_dict_get(index, s_keys + (size_t)index * DICT_KEY_BYTES);
  s_count = (uint16_t)count;
  s_loaded = true;
cleanup:
  memset(s_key, 0, sizeof(s_key));
  if (has_storage)
    vfs_sdcard_release();
  bool reported = false;
  while (has_lease) {
    esp_err_t release_error = power_manager_no_sleep_release();
    if (release_error == ESP_OK) {
      has_lease = false;
    } else {
      if (!reported) {
        ESP_LOGW(TAG, "Dictionary power cleanup pending: %s", esp_err_to_name(release_error));
        led_signal_warning();
        reported = true;
      }
      vTaskDelay(pdMS_TO_TICKS(DICT_RETRY_MS));
    }
  }
  s_error = error;
  if (error == ESP_OK) {
    ESP_LOGI(TAG,
             "%s",
             s_add ? (s_duplicate ? "Key already present" : "Dictionary key saved")
                   : "Dictionary loaded");
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Dictionary operation failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_busy, false);
  vTaskDelete(NULL);
}

static bool start_worker(void) {
  atomic_store(&s_busy, true);
  if (xTaskCreatePinnedToCore(worker,
                              "nfc_dictionary",
                              DICT_STACK_BYTES,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) == pdPASS)
    return true;
  s_error = ESP_ERR_NO_MEM;
  memset(s_key, 0, sizeof(s_key));
  atomic_store(&s_busy, false);
  ESP_LOGE(TAG, "Cannot allocate dictionary worker");
  led_signal_error();
  return false;
}

uint8_t host_nfc_dictionary_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length != 0 && request->payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_DICT_START) {
    if (request->length != 0 || request->capacity < DICT_TICKET_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (!host_link_operations_are_idle())
      return SPI_STATUS_BUSY;
    s_keys =
        heap_caps_calloc(MF_KEY_DICT_MAX_KEYS, DICT_KEY_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_keys == NULL) {
      ESP_LOGE(TAG, "Cannot allocate dictionary snapshot in PSRAM");
      led_signal_error();
      return SPI_STATUS_ERROR;
    }
    s_add = false;
    s_loaded = false;
    s_duplicate = false;
    s_count = 0;
    s_error = ESP_OK;
    atomic_store(&s_cancel, false);
    atomic_store(&s_owned, true);
    if (!start_worker()) {
      host_nfc_dictionary_stop();
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(request->out, &s_ticket, DICT_TICKET_BYTES);
    request->out_length = DICT_TICKET_BYTES;
    return SPI_STATUS_OK;
  }
  if (request->command < SPI_ID_NFC_DICT_STATUS || request->command > SPI_ID_NFC_DICT_ADD ||
      request->length < DICT_TICKET_BYTES || !atomic_load(&s_owned))
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket;
  memcpy(&ticket, request->payload, sizeof(ticket));
  if (ticket != s_ticket)
    return SPI_STATUS_INVALID_ARG;
  bool busy = atomic_load(&s_busy);
  if (request->command == SPI_ID_NFC_DICT_STOP) {
    if (request->length != DICT_TICKET_BYTES || request->capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    host_nfc_dictionary_stop();
    request->out[0] = host_nfc_dictionary_is_active();
    request->out_length = 1;
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_NFC_DICT_STATUS) {
    if (request->length != DICT_TICKET_BYTES || request->capacity < DICT_STATUS_BYTES)
      return SPI_STATUS_INVALID_ARG;
    memset(request->out, 0, DICT_STATUS_BYTES);
    memcpy(request->out, &s_ticket, DICT_TICKET_BYTES);
    request->out[DICT_TICKET_BYTES] = busy;
    if (!busy) {
      request->out[DICT_TICKET_BYTES + 1] = s_duplicate;
      memcpy(request->out + DICT_COUNT_OFFSET, &s_count, sizeof(s_count));
      int32_t error = s_error;
      memcpy(request->out + DICT_ERROR_OFFSET, &error, sizeof(error));
    }
    request->out_length = DICT_STATUS_BYTES;
    return SPI_STATUS_OK;
  }
  if (busy || atomic_load(&s_cancel))
    return SPI_STATUS_BUSY;
  if (request->command == SPI_ID_NFC_DICT_ADD) {
    if (!s_loaded || request->length != DICT_TICKET_BYTES + DICT_KEY_BYTES)
      return SPI_STATUS_INVALID_ARG;
    memcpy(s_key, request->payload + DICT_TICKET_BYTES, DICT_KEY_BYTES);
    s_add = true;
    s_duplicate = false;
    return start_worker() ? SPI_STATUS_OK : SPI_STATUS_ERROR;
  }
  if (request->length != DICT_KEY_BYTES || s_error != ESP_OK)
    return SPI_STATUS_INVALID_ARG;
  uint16_t first;
  memcpy(&first, request->payload + DICT_TICKET_BYTES, sizeof(first));
  if (first > s_count)
    return SPI_STATUS_INVALID_ARG;
  uint16_t count = s_count - first;
  if (count > DICT_PAGE_KEYS)
    count = DICT_PAGE_KEYS;
  size_t bytes = (size_t)count * DICT_KEY_BYTES;
  if (request->capacity < DICT_PAGE_HEADER + bytes)
    return SPI_STATUS_INVALID_ARG;
  memcpy(request->out, &s_ticket, DICT_TICKET_BYTES);
  memcpy(request->out + DICT_TICKET_BYTES, &first, sizeof(first));
  memcpy(request->out + DICT_COUNT_OFFSET, &count, sizeof(count));
  memcpy(request->out + DICT_PAGE_HEADER, s_keys + (size_t)first * DICT_KEY_BYTES, bytes);
  request->out_length = DICT_PAGE_HEADER + bytes;
  return SPI_STATUS_OK;
}
