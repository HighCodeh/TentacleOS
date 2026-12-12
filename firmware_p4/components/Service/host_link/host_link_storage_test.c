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

#include "host_link_storage_test.h"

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

#define TEST_STACK_BYTES  6144U
#define TEST_STATUS_BYTES 15U
#define TEST_ERROR_OFFSET 3U
#define TEST_READ_OFFSET  7U
#define TEST_WRITE_OFFSET 11U

static const char *TAG = "HOST_SD_TEST";
static atomic_bool s_pending, s_cancel;
static atomic_uint_least8_t s_percent;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static float s_read_rate, s_write_rate;

bool host_storage_test_is_active(void) {
  return atomic_load(&s_pending);
}

void host_storage_test_stop(void) {
  if (host_storage_test_is_active())
    atomic_store(&s_cancel, true);
}

static bool progress(uint8_t percent, void *context) {
  (void)context;
  atomic_store(&s_percent, percent);
  return !atomic_load(&s_cancel);
}

static void worker(void *context) {
  (void)context;
  float read_rate = 0, write_rate = 0;
  esp_err_t error = vfs_sdcard_benchmark_progress(&read_rate, &write_rate, progress, NULL);
  vfs_sdcard_release();
  s_read_rate = read_rate;
  s_write_rate = write_rate;
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "SD read/write test completed");
    led_signal_info();
  } else if (!atomic_load(&s_cancel)) {
    ESP_LOGW(TAG, "SD read/write test failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}

uint8_t host_storage_test_handle(uint16_t command,
                                 const uint8_t *payload,
                                 uint16_t length,
                                 uint8_t *out,
                                 uint16_t capacity,
                                 uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_STORAGE_TEST_START) {
    if (length != 0 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    if (!vfs_sdcard_try_acquire()) {
      atomic_store(&s_pending, false);
      return SPI_STATUS_BUSY;
    }
    if (!vfs_sdcard_is_mounted()) {
      vfs_sdcard_release();
      atomic_store(&s_pending, false);
      return SPI_STATUS_ERROR;
    }
    atomic_store(&s_cancel, false);
    atomic_store(&s_percent, 0);
    atomic_store(&s_error, ESP_OK);
    s_read_rate = s_write_rate = 0;
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_sd_test",
                                        TEST_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate SD test worker in PSRAM");
      led_signal_error();
      vfs_sdcard_release();
      atomic_store(&s_pending, false);
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(out, &s_ticket, sizeof(s_ticket));
    *out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_STORAGE_TEST_STATUS && command != SPI_ID_HOST_STORAGE_TEST_STOP)
    return SPI_STATUS_UNSUPPORTED;
  bool is_session_stop = command == SPI_ID_HOST_STORAGE_TEST_STOP && length == 0;
  if ((!is_session_stop && length != sizeof(s_ticket)) || capacity < TEST_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (command == SPI_ID_HOST_STORAGE_TEST_STOP)
    host_storage_test_stop();
  bool is_pending = atomic_load(&s_pending);
  memset(out, 0, TEST_STATUS_BYTES);
  out[0] = is_pending;
  out[1] = atomic_load(&s_percent);
  out[2] = atomic_load(&s_cancel);
  if (!is_pending) {
    int32_t error = atomic_load(&s_error);
    memcpy(out + TEST_ERROR_OFFSET, &error, sizeof(error));
    memcpy(out + TEST_READ_OFFSET, &s_read_rate, sizeof(s_read_rate));
    memcpy(out + TEST_WRITE_OFFSET, &s_write_rate, sizeof(s_write_rate));
  }
  *out_length = TEST_STATUS_BYTES;
  return SPI_STATUS_OK;
}
