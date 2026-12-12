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

#include "host_link_audio_spectrum.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "audio_i2s.h"
#include "audio_spectrum_math.h"
#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"

#define SPECTRUM_STACK_BYTES    8192U
#define SPECTRUM_STATUS_BYTES   62U
#define SPECTRUM_LEASE_MS       10000U
#define SPECTRUM_CLEANUP_MS     100U
#define SPECTRUM_READ_RETRIES   3U
#define SPECTRUM_ERROR_OFFSET   2U
#define SPECTRUM_FRAME_OFFSET   6U
#define SPECTRUM_PEAK_OFFSET    10U
#define SPECTRUM_CLIP_OFFSET    12U
#define SPECTRUM_CLEANUP_OFFSET 13U
#define SPECTRUM_BANDS_OFFSET   14U
#define SPECTRUM_BAND_SCALE     1000.0f
#define SPECTRUM_DB_SCALE       100.0f
#define SPECTRUM_DB_FLOOR       (-6000)

static const char *TAG = "HOST_AUDIO_SPECTRUM";
static atomic_bool s_pending, s_cancel, s_cleanup;
static atomic_int_least32_t s_error;
static atomic_uint_least32_t s_last_poll;
static uint32_t s_ticket;
static const uint8_t s_owner;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_sequence;
static uint16_t s_bands[AUDIO_SPECTRUM_MATH_BANDS];
static int16_t s_peak = SPECTRUM_DB_FLOOR;
static bool s_clip;

bool host_audio_spectrum_is_active(void) {
  return atomic_load(&s_pending);
}

void host_audio_spectrum_stop(void) {
  if (host_audio_spectrum_is_active())
    atomic_store(&s_cancel, true);
}

static void worker(void *argument) {
  (void)argument;
  audio_spectrum_math_t *math = NULL;
  int16_t *samples = NULL;
  esp_err_t error = audio_spectrum_math_create(&math);
  if (error != ESP_OK)
    goto cleanup;
  samples = heap_caps_malloc(AUDIO_SPECTRUM_MATH_SAMPLES * sizeof(*samples),
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (samples == NULL) {
    ESP_LOGE(TAG, "Cannot allocate microphone samples in PSRAM");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  if (atomic_load(&s_cancel))
    goto cleanup;
  error = audio_i2s_mic_session_start(&s_owner, AUDIO_SPECTRUM_MATH_RATE);
  if (error != ESP_OK)
    goto cleanup;
  while (!atomic_load(&s_cancel)) {
    if ((TickType_t)(xTaskGetTickCount() - atomic_load(&s_last_poll)) >=
        pdMS_TO_TICKS(SPECTRUM_LEASE_MS)) {
      error = ESP_ERR_TIMEOUT;
      break;
    }
    uint16_t filled = 0, retries = 0;
    while (filled < AUDIO_SPECTRUM_MATH_SAMPLES && !atomic_load(&s_cancel)) {
      if ((TickType_t)(xTaskGetTickCount() - atomic_load(&s_last_poll)) >=
          pdMS_TO_TICKS(SPECTRUM_LEASE_MS)) {
        error = ESP_ERR_TIMEOUT;
        break;
      }
      int got = audio_i2s_mic_session_read(
          &s_owner, samples + filled, AUDIO_SPECTRUM_MATH_SAMPLES - filled);
      if (got <= 0) {
        if (++retries >= SPECTRUM_READ_RETRIES) {
          error = ESP_ERR_TIMEOUT;
          break;
        }
        vTaskDelay(1);
        continue;
      }
      filled += got;
      retries = 0;
    }
    if (error != ESP_OK || atomic_load(&s_cancel))
      break;
    audio_spectrum_math_frame_t frame;
    error = audio_spectrum_math_process(math, samples, &frame);
    if (error != ESP_OK)
      break;
    portENTER_CRITICAL(&s_lock);
    s_peak = (int16_t)(frame.peak_db * SPECTRUM_DB_SCALE);
    s_clip = frame.is_clipped;
    for (uint16_t band = 0; band < AUDIO_SPECTRUM_MATH_BANDS; band++)
      s_bands[band] = (uint16_t)(frame.bands[band] * SPECTRUM_BAND_SCALE);
    s_sequence++;
    portEXIT_CRITICAL(&s_lock);
    vTaskDelay(1);
  }
cleanup:
  atomic_store(&s_cleanup, true);
  atomic_store(&s_error, error);
  for (;;) {
    esp_err_t stopped = audio_i2s_mic_session_stop(&s_owner);
    if (stopped == ESP_OK || stopped == ESP_ERR_NOT_FOUND)
      break;
    atomic_store(&s_error, stopped);
    vTaskDelay(pdMS_TO_TICKS(SPECTRUM_CLEANUP_MS));
  }
  free(samples);
  audio_spectrum_math_destroy(math);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Audio spectrum stopped: %s", esp_err_to_name(error));
    led_signal_warning();
  } else {
    ESP_LOGI(TAG, "Audio spectrum stopped");
    led_signal_info();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_cleanup, false);
  atomic_store(&s_pending, false);
  vTaskDeleteWithCaps(NULL);
}

uint8_t host_audio_spectrum_handle(uint16_t command,
                                   const uint8_t *payload,
                                   uint16_t length,
                                   uint8_t *out,
                                   uint16_t capacity,
                                   uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_AUDIO_SPECTRUM_START) {
    if (length != 0 || capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    atomic_store(&s_cancel, false);
    atomic_store(&s_cleanup, false);
    atomic_store(&s_error, ESP_OK);
    atomic_store(&s_last_poll, xTaskGetTickCount());
    portENTER_CRITICAL(&s_lock);
    s_sequence = 0;
    s_peak = SPECTRUM_DB_FLOOR;
    s_clip = false;
    memset(s_bands, 0, sizeof(s_bands));
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "host_audio_fft",
                                        SPECTRUM_STACK_BYTES,
                                        NULL,
                                        SYS_PRIO_SERVICE_LO,
                                        NULL,
                                        SYS_CORE_RADIO,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      ESP_LOGE(TAG, "Cannot allocate spectrum worker in PSRAM");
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
  if (command != SPI_ID_AUDIO_SPECTRUM_STATUS && command != SPI_ID_AUDIO_SPECTRUM_STOP)
    return SPI_STATUS_UNSUPPORTED;
  bool is_session_stop = command == SPI_ID_AUDIO_SPECTRUM_STOP && length == 0;
  if ((!is_session_stop && length != sizeof(s_ticket)) || capacity < SPECTRUM_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (!is_session_stop) {
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  atomic_store(&s_last_poll, xTaskGetTickCount());
  if (command == SPI_ID_AUDIO_SPECTRUM_STOP)
    host_audio_spectrum_stop();
  memset(out, 0, SPECTRUM_STATUS_BYTES);
  out[0] = atomic_load(&s_pending);
  out[1] = atomic_load(&s_cancel);
  int32_t error = atomic_load(&s_error);
  memcpy(out + SPECTRUM_ERROR_OFFSET, &error, sizeof(error));
  out[SPECTRUM_CLEANUP_OFFSET] = atomic_load(&s_cleanup);
  portENTER_CRITICAL(&s_lock);
  memcpy(out + SPECTRUM_FRAME_OFFSET, &s_sequence, sizeof(s_sequence));
  memcpy(out + SPECTRUM_PEAK_OFFSET, &s_peak, sizeof(s_peak));
  out[SPECTRUM_CLIP_OFFSET] = s_clip;
  memcpy(out + SPECTRUM_BANDS_OFFSET, s_bands, sizeof(s_bands));
  portEXIT_CRITICAL(&s_lock);
  *out_length = SPECTRUM_STATUS_BYTES;
  return SPI_STATUS_OK;
}
