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

#include "host_link_storage_format.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "vfs_sdcard.h"

#define FORMAT_STACK_BYTES  6144U
#define FORMAT_STATUS_BYTES 7U
#define FORMAT_ERROR_OFFSET 3U

static const char *TAG = "HOST_SD_FORMAT";
static atomic_bool s_pending, s_cancel;
static atomic_uint_least8_t s_percent;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static bool s_exfat;

bool host_storage_format_is_active(void) {
  return atomic_load(&s_pending);
}

void host_storage_format_stop(void) {
  if (host_storage_format_is_active())
    atomic_store(&s_cancel, true);
}

static bool progress(const char *stage, uint8_t percent, void *context) {
  (void)stage;
  (void)context;
  atomic_store(&s_percent, percent);
  return !atomic_load(&s_cancel);
}

static void worker(void *context) {
  (void)context;
  esp_err_t error = vfs_sdcard_format_with_progress(s_exfat, progress, NULL);
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "SD format completed");
    led_signal_info();
  } else if (!atomic_load(&s_cancel)) {
    ESP_LOGW(TAG, "SD format failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}

uint8_t host_storage_format_handle(uint16_t command,
                                   const uint8_t *payload,
                                   uint16_t length,
                                   uint8_t *out,
                                   uint16_t capacity,
                                   uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_STORAGE_FORMAT_START) {
    if (length != 1 || payload == NULL || payload[0] > 1 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    atomic_store(&s_cancel, false);
    atomic_store(&s_percent, 0);
    atomic_store(&s_error, ESP_OK);
    s_exfat = payload[0] != 0;
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_sd_format",
                                        FORMAT_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate SD format worker in PSRAM");
      led_signal_error();
      atomic_store(&s_pending, false);
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_STORAGE_FORMAT_STATUS && command != SPI_ID_HOST_STORAGE_FORMAT_STOP)
    return SPI_STATUS_UNSUPPORTED;
  bool is_session_stop = command == SPI_ID_HOST_STORAGE_FORMAT_STOP && length == 0;
  if ((!is_session_stop && length != sizeof(s_ticket)) || capacity < FORMAT_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (command == SPI_ID_HOST_STORAGE_FORMAT_STOP)
    host_storage_format_stop();
  bool is_pending = atomic_load(&s_pending);
  memset(out, 0, FORMAT_STATUS_BYTES);
  out[0] = is_pending;
  out[1] = atomic_load(&s_percent);
  out[2] = atomic_load(&s_cancel);
  if (!is_pending) {
    int32_t error = atomic_load(&s_error);
    memcpy(out + FORMAT_ERROR_OFFSET, &error, sizeof(error));
  }
  *out_length = FORMAT_STATUS_BYTES;
  return SPI_STATUS_OK;
}
