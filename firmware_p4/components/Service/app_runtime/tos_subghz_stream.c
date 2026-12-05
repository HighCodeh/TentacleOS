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

#include "tos_subghz_stream.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "subghz_capture.h"
#include "subghz_protocol_registry.h"
#include "sys_prio.h"

static const char *TAG = "SUBGHZ_STREAM";

#define STREAM_SYMBOLS   512U
#define STREAM_BLOCKS    16U
#define STREAM_PULSES    1024U
#define STREAM_STRIDE    512U
#define STREAM_JOBS      64U
#define STREAM_FILTER_US 15U
#define STREAM_STACK     8192U

typedef struct {
  int32_t raw[STREAM_PULSES];
  size_t count;
  tos_subghz_signal_t signal;
} tos_subghz_stream_job_t;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static subghz_capture_t *s_capture;
static tos_subghz_stream_job_t *s_jobs;
static int32_t *s_window;
static size_t s_window_count, s_pending_pulses;
static uint32_t s_frequency, s_event_sequence, s_next_event_sequence, s_arm_sequence;
static unsigned s_job_head, s_decode_cursor, s_result_tail;
static bool s_is_decoding, s_has_started;
static unsigned s_job_high_water;
static uint64_t s_max_decode_us;
static atomic_bool s_is_accepting;
static atomic_int s_error;
static TaskHandle_t s_decoder;

void tos_subghz_stream_fail(esp_err_t error) {
  if (error == ESP_OK)
    return;
  int expected = ESP_OK;
  atomic_compare_exchange_strong(&s_error, &expected, error);
  atomic_store(&s_is_accepting, false);
}
esp_err_t tos_subghz_stream_error(void) {
  return atomic_load(&s_error);
}
static void decode_task(void *unused) {
  (void)unused;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    for (;;) {
      portENTER_CRITICAL(&s_lock);
      tos_subghz_stream_job_t *job = atomic_load(&s_is_accepting) &&
                                             atomic_load(&s_error) == ESP_OK &&
                                             s_decode_cursor != s_job_head
                                         ? &s_jobs[s_decode_cursor % STREAM_JOBS]
                                         : NULL;
      if (job != NULL)
        s_is_decoding = true;
      portEXIT_CRITICAL(&s_lock);
      if (job == NULL)
        break;
      subghz_data_t data = {0};
      tos_subghz_signal_t result = {.freq_hz = s_frequency};
      uint64_t decode_started = esp_timer_get_time();
      result.decoded = subghz_protocol_registry_decode_all(job->raw, job->count, &data);
      uint64_t decode_us = (uint64_t)esp_timer_get_time() - decode_started;
      if (result.decoded) {
        if (data.protocol_name != NULL)
          strlcpy(result.protocol, data.protocol_name, sizeof(result.protocol));
        result.value = data.raw_value;
        result.serial = data.serial;
        result.bit_count = data.bit_count;
        result.btn = data.btn;
      }
      portENTER_CRITICAL(&s_lock);
      if (atomic_load(&s_is_accepting) && atomic_load(&s_error) == ESP_OK) {
        job->signal = result;
        ++s_decode_cursor;
      }
      if (decode_us > s_max_decode_us)
        s_max_decode_us = decode_us;
      s_is_decoding = false;
      portEXIT_CRITICAL(&s_lock);
      vTaskDelay(1);
    }
  }
}
bool tos_subghz_stream_allocated(void) {
  return s_capture != NULL;
}
esp_err_t tos_subghz_stream_start(uint32_t frequency) {
  if (s_capture != NULL)
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = subghz_capture_create(STREAM_SYMBOLS, STREAM_BLOCKS, &s_capture);
  if (error != ESP_OK)
    return error;
  s_jobs = heap_caps_calloc(STREAM_JOBS, sizeof(*s_jobs), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  s_window =
      heap_caps_malloc(STREAM_PULSES * sizeof(*s_window), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_jobs == NULL || s_window == NULL) {
    ESP_LOGE(TAG, "Cannot allocate bounded decode jobs or rolling window");
    (void)tos_subghz_stream_close();
    return ESP_ERR_NO_MEM;
  }
  if (s_decoder == NULL && xTaskCreatePinnedToCore(decode_task,
                                                   "subghz_decode",
                                                   STREAM_STACK,
                                                   NULL,
                                                   SYS_PRIO_SERVICE_LO,
                                                   &s_decoder,
                                                   SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create persistent decoder worker");
    (void)tos_subghz_stream_close();
    return ESP_ERR_NO_MEM;
  }
  s_has_started = true;
  s_job_high_water = 0;
  s_max_decode_us = 0;
  s_frequency = frequency;
  s_window_count = s_pending_pulses = 0;
  s_event_sequence = s_next_event_sequence = s_arm_sequence = 0;
  portENTER_CRITICAL(&s_lock);
  s_job_head = s_decode_cursor = s_result_tail = 0;
  atomic_store(&s_error, ESP_OK);
  atomic_store(&s_is_accepting, true);
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}
void tos_subghz_stream_cancel(void) {
  portENTER_CRITICAL(&s_lock);
  atomic_store(&s_is_accepting, false);
  portEXIT_CRITICAL(&s_lock);
}
esp_err_t tos_subghz_stream_close(void) {
  tos_subghz_stream_cancel();
  portENTER_CRITICAL(&s_lock);
  bool is_busy = s_is_decoding;
  portEXIT_CRITICAL(&s_lock);
  if (is_busy)
    return ESP_ERR_TIMEOUT;
  if (s_has_started) {
    // One finite summary after callbacks and decoder are quiescent; no acquisition UART logging.
    ESP_LOGI(TAG,
             "STOP hz=%lu ring_peak=%u jobs_peak=%u submitted=%u decoded=%u consumed=%u "
             "max_decode_us=%llu error=%d",
             (unsigned long)s_frequency,
             (unsigned)subghz_capture_high_water(s_capture),
             s_job_high_water,
             s_job_head,
             s_decode_cursor,
             s_result_tail,
             (unsigned long long)s_max_decode_us,
             atomic_load(&s_error));
    s_has_started = false;
  }
  subghz_capture_destroy(s_capture);
  s_capture = NULL;
  free(s_jobs);
  free(s_window);
  s_jobs = NULL;
  s_window = NULL;
  return ESP_OK;
}
esp_err_t tos_subghz_stream_push_isr(const rmt_rx_done_event_data_t *event, uint32_t arm) {
  if (!atomic_load(&s_is_accepting))
    return ESP_ERR_INVALID_STATE;
  if (s_event_sequence == UINT32_MAX) {
    tos_subghz_stream_fail(ESP_ERR_INVALID_SIZE);
    return ESP_ERR_INVALID_SIZE;
  }
  const subghz_capture_block_t block = {.symbols = event->received_symbols,
                                        .count = event->num_symbols,
                                        .event_sequence = ++s_event_sequence,
                                        .arm_sequence = arm,
                                        .is_last = event->flags.is_last};
  esp_err_t error = subghz_capture_push_isr(s_capture, &block);
  tos_subghz_stream_fail(error);
  return error;
}
static esp_err_t submit_window(void) {
  if (s_window_count == 0 || s_pending_pulses == 0)
    return ESP_OK;
  portENTER_CRITICAL(&s_lock);
  bool is_full = s_job_head - s_result_tail == STREAM_JOBS;
  unsigned head = s_job_head;
  portEXIT_CRITICAL(&s_lock);
  if (is_full)
    return ESP_ERR_NO_MEM;
  tos_subghz_stream_job_t *job = &s_jobs[head % STREAM_JOBS];
  memcpy(job->raw, s_window, s_window_count * sizeof(*s_window));
  job->count = s_window_count;
  portENTER_CRITICAL(&s_lock);
  ++s_job_head;
  if (s_job_head - s_result_tail > s_job_high_water)
    s_job_high_water = s_job_head - s_result_tail;
  portEXIT_CRITICAL(&s_lock);
  s_pending_pulses = 0;
  xTaskNotifyGive(s_decoder);
  return ESP_OK;
}
static esp_err_t append_pulse(int32_t pulse) {
  s_window[s_window_count++] = pulse;
  ++s_pending_pulses;
  if (s_window_count != STREAM_PULSES &&
      !(s_window_count == STREAM_STRIDE && s_pending_pulses == STREAM_STRIDE))
    return ESP_OK;
  esp_err_t error = submit_window();
  if (s_window_count == STREAM_PULSES) {
    memmove(s_window, s_window + STREAM_STRIDE, STREAM_STRIDE * sizeof(*s_window));
    s_window_count = STREAM_STRIDE;
  }
  return error;
}
esp_err_t tos_subghz_stream_drain(void) {
  esp_err_t error = atomic_load(&s_error);
  if (error != ESP_OK)
    return error;
  if (!atomic_load(&s_is_accepting))
    return ESP_ERR_INVALID_STATE;
  subghz_capture_block_t block;
  while (subghz_capture_acquire(s_capture, &block)) {
    if (block.arm_sequence != s_arm_sequence || block.event_sequence != s_next_event_sequence) {
      // A new receive arm or a discontinuity never inherits the preceding decode window.
      s_window_count = s_pending_pulses = 0;
    }
    s_arm_sequence = block.arm_sequence;
    s_next_event_sequence = block.event_sequence + 1U;
    for (size_t i = 0; i < block.count && error == ESP_OK; ++i) {
      rmt_symbol_word_t symbol = block.symbols[i];
      if (symbol.duration0 >= STREAM_FILTER_US)
        error =
            append_pulse(symbol.level0 ? (int32_t)symbol.duration0 : -(int32_t)symbol.duration0);
      if (error == ESP_OK && symbol.duration1 >= STREAM_FILTER_US)
        error =
            append_pulse(symbol.level1 ? (int32_t)symbol.duration1 : -(int32_t)symbol.duration1);
    }
    if (block.is_last) {
      if (error == ESP_OK)
        error = submit_window();
      s_window_count = s_pending_pulses = 0;
      s_arm_sequence = 0;
    }
    subghz_capture_release(s_capture);
    if (error == ESP_OK)
      error = atomic_load(&s_error);
    if (error != ESP_OK)
      break;
  }
  tos_subghz_stream_fail(error);
  return error;
}
esp_err_t tos_subghz_stream_finish_input(void) {
  esp_err_t error = tos_subghz_stream_drain();
  if (error == ESP_OK)
    error = submit_window();
  tos_subghz_stream_fail(error);
  return error;
}
bool tos_subghz_stream_pending(void) {
  portENTER_CRITICAL(&s_lock);
  bool has_pending = s_result_tail != s_job_head;
  portEXIT_CRITICAL(&s_lock);
  return has_pending;
}
bool tos_subghz_stream_ready(void) {
  portENTER_CRITICAL(&s_lock);
  bool is_ready = atomic_load(&s_is_accepting) && atomic_load(&s_error) == ESP_OK &&
                  s_result_tail != s_decode_cursor;
  portEXIT_CRITICAL(&s_lock);
  return is_ready;
}
int tos_subghz_stream_poll(tos_subghz_signal_t *out_signal, int32_t *out_raw, size_t *out_count) {
  if (out_signal == NULL || out_raw == NULL || out_count == NULL)
    return -ESP_ERR_INVALID_ARG;
  esp_err_t error = atomic_load(&s_error);
  if (error != ESP_OK)
    return error > ESP_OK ? -error : error;
  if (!tos_subghz_stream_ready())
    return 0;
  tos_subghz_stream_job_t *job = &s_jobs[s_result_tail % STREAM_JOBS];
  memcpy(out_raw, job->raw, job->count * sizeof(*out_raw));
  portENTER_CRITICAL(&s_lock);
  error = atomic_load(&s_error);
  bool is_accepting = atomic_load(&s_is_accepting);
  if (error == ESP_OK && is_accepting) {
    *out_signal = job->signal;
    *out_count = job->count;
    ++s_result_tail;
  }
  portEXIT_CRITICAL(&s_lock);
  return error != ESP_OK ? (error > ESP_OK ? -error : error) : (is_accepting ? 1 : 0);
}
