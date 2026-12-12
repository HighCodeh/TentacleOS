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

#include "host_link_motion.h"

#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "imu_motion.h"
#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"

#define MOTION_STACK_BYTES    4096U
#define MOTION_STATUS_BYTES   124U
#define MOTION_POLL_MS        50U
#define MOTION_LEASE_MS       10000U
#define MOTION_CONTROL_BYTES  5U
#define MOTION_ERROR_OFFSET   8U
#define MOTION_SAMPLES_OFFSET 12U
#define MOTION_ERRORS_OFFSET  16U
#define MOTION_GAPS_OFFSET    20U
#define MOTION_ZERO_OFFSET    24U
#define MOTION_AGE_OFFSET     28U
#define MOTION_MATRIX_OFFSET  32U
#define MOTION_ANGLES_OFFSET  68U
#define MOTION_ACCEL_OFFSET   80U
#define MOTION_GYRO_OFFSET    92U
#define MOTION_BIAS_OFFSET    104U
#define MOTION_TEMP_OFFSET    116U
#define MOTION_RATE_OFFSET    120U
#define MOTION_US_PER_MS      1000U
#define MOTION_REQ_CENTER     1U
#define MOTION_REQ_ZERO       2U

static const char *TAG = "HOST_MOTION";
static atomic_bool s_pending, s_cancel, s_cleanup;
static atomic_uint_least32_t s_last_poll;
static atomic_uint_least8_t s_request;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static imu_motion_snapshot_t s_snapshot;

bool host_motion_is_active(void) {
  return atomic_load(&s_pending);
}
void host_motion_stop(void) {
  if (host_motion_is_active())
    atomic_store(&s_cancel, true);
}
static void publish(void) {
  imu_motion_snapshot_t value;
  imu_motion_snapshot(&value);
  portENTER_CRITICAL(&s_lock);
  s_snapshot = value;
  portEXIT_CRITICAL(&s_lock);
}
static void worker(void *argument) {
  (void)argument;
  esp_err_t error = ESP_OK;
  bool has_service = false;
  if (atomic_load(&s_cancel))
    goto cleanup;
  error = imu_motion_start();
  if (error != ESP_OK)
    goto cleanup;
  has_service = true;
  while (!atomic_load(&s_cancel)) {
    publish();
    imu_motion_snapshot_t value;
    imu_motion_snapshot(&value);
    if (!value.running) {
      error = value.error;
      break;
    }
    if ((TickType_t)(xTaskGetTickCount() - atomic_load(&s_last_poll)) >=
        pdMS_TO_TICKS(MOTION_LEASE_MS)) {
      error = ESP_ERR_TIMEOUT;
      break;
    }
    uint8_t request = atomic_exchange(&s_request, 0);
    if (request != 0)
      imu_motion_request(request == MOTION_REQ_ZERO);
    vTaskDelay(pdMS_TO_TICKS(MOTION_POLL_MS));
  }
cleanup:
  atomic_store(&s_cleanup, true);
  atomic_store(&s_error, error);
  if (has_service) {
    for (;;) {
      esp_err_t stopped = imu_motion_stop();
      publish();
      if (stopped == ESP_OK)
        break;
      atomic_store(&s_error, stopped);
      vTaskDelay(pdMS_TO_TICKS(MOTION_POLL_MS));
    }
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Motion session stopped: %s", esp_err_to_name(error));
    led_signal_warning();
  } else {
    ESP_LOGI(TAG, "Motion session stopped");
    led_signal_info();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_cleanup, false);
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}
uint8_t host_motion_handle(uint16_t command,
                           const uint8_t *payload,
                           uint16_t length,
                           uint8_t *out,
                           uint16_t capacity,
                           uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_MOTION_START) {
    if (length != 0 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    atomic_store(&s_cancel, false);
    atomic_store(&s_cleanup, false);
    atomic_store(&s_request, 0);
    atomic_store(&s_error, ESP_OK);
    atomic_store(&s_last_poll, xTaskGetTickCount());
    portENTER_CRITICAL(&s_lock);
    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.matrix[0] = s_snapshot.matrix[4] = s_snapshot.matrix[8] = 1;
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_motion",
                                        MOTION_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate Motion session worker in PSRAM");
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
  bool is_control = command == SPI_ID_HOST_MOTION_CONTROL;
  bool is_stop = command == SPI_ID_HOST_MOTION_STOP;
  if (!is_control && !is_stop && command != SPI_ID_HOST_MOTION_STATUS)
    return SPI_STATUS_UNSUPPORTED;
  bool is_session_stop = is_stop && length == 0;
  if ((!is_session_stop && length != (is_control ? MOTION_CONTROL_BYTES : sizeof(s_ticket))) ||
      capacity < MOTION_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (is_control && (payload[sizeof(s_ticket)] > 1 || !host_motion_is_active() ||
                     atomic_load(&s_cancel) || atomic_load(&s_cleanup)))
    return SPI_STATUS_INVALID_ARG;
  if (is_control)
    atomic_store(&s_request, payload[sizeof(s_ticket)] ? MOTION_REQ_ZERO : MOTION_REQ_CENTER);
  if (is_stop)
    host_motion_stop();
  atomic_store(&s_last_poll, xTaskGetTickCount());
  imu_motion_snapshot_t value;
  portENTER_CRITICAL(&s_lock);
  value = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
  memset(out, 0, MOTION_STATUS_BYTES);
  out[0] = atomic_load(&s_pending);
  out[1] = atomic_load(&s_cancel);
  out[2] = value.running;
  out[3] = value.calibrated;
  out[4] = value.zeroing;
  out[5] = atomic_load(&s_cleanup);
  int32_t error = atomic_load(&s_error);
  if (error == ESP_OK)
    error = value.error;
  memcpy(out + MOTION_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + MOTION_SAMPLES_OFFSET, &value.samples, sizeof(value.samples));
  memcpy(out + MOTION_ERRORS_OFFSET, &value.errors, sizeof(value.errors));
  memcpy(out + MOTION_GAPS_OFFSET, &value.gaps, sizeof(value.gaps));
  memcpy(out + MOTION_ZERO_OFFSET, &value.zero_count, sizeof(value.zero_count));
  int64_t elapsed = (esp_timer_get_time() - value.sample_us) / MOTION_US_PER_MS;
  uint32_t age = !value.sample_us       ? UINT32_MAX
                 : elapsed < 0          ? 0
                 : elapsed > UINT32_MAX ? UINT32_MAX
                                        : (uint32_t)elapsed;
  memcpy(out + MOTION_AGE_OFFSET, &age, sizeof(age));
  memcpy(out + MOTION_MATRIX_OFFSET, value.matrix, sizeof(value.matrix));
  memcpy(out + MOTION_ANGLES_OFFSET, value.angles, sizeof(value.angles));
  memcpy(out + MOTION_ACCEL_OFFSET, value.accel, sizeof(value.accel));
  memcpy(out + MOTION_GYRO_OFFSET, value.gyro, sizeof(value.gyro));
  memcpy(out + MOTION_BIAS_OFFSET, value.bias, sizeof(value.bias));
  memcpy(out + MOTION_TEMP_OFFSET, &value.temperature, sizeof(value.temperature));
  memcpy(out + MOTION_RATE_OFFSET, &value.rate_hz, sizeof(value.rate_hz));
  *out_length = MOTION_STATUS_BYTES;
  return SPI_STATUS_OK;
}
