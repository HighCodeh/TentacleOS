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

#include "mic_recording_playback.h"

#include <stdatomic.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio_i2s.h"
#include "led_control.h"
#include "mic_recording_codec.h"
#include "power_manager.h"

#define PLAYBACK_CHUNK_SAMPLES    512U
#define PLAYBACK_CLEANUP_DELAY_MS 100U

static const char *TAG = "MIC_RECORDING_PLAYBACK";
static atomic_bool s_active;

esp_err_t mic_recording_playback_run(const int16_t *pcm,
                                     size_t count,
                                     bool is_looping,
                                     mic_recording_playback_cancel_cb_t cancel,
                                     mic_recording_playback_progress_cb_t progress,
                                     void *context) {
  if (pcm == NULL || count == 0 || count > MIC_RECORDING_CODEC_MAX_SAMPLES ||
      (is_looping && cancel == NULL))
    return ESP_ERR_INVALID_ARG;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_active, &expected, true))
    return ESP_ERR_INVALID_STATE;
  bool has_power = false, has_stream = false;
  esp_err_t error = ESP_OK;
  uint32_t repeats = 0;
  if (cancel != NULL && cancel(context))
    goto cleanup;
  error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  has_power = true;
  error = audio_i2s_stream_start(MIC_RECORDING_CODEC_RATE);
  if (error != ESP_OK)
    goto cleanup;
  has_stream = true;
  do {
    size_t position = 0;
    while (position < count) {
      if (cancel != NULL && cancel(context))
        goto cleanup;
      size_t wanted = count - position;
      if (wanted > PLAYBACK_CHUNK_SAMPLES)
        wanted = PLAYBACK_CHUNK_SAMPLES;
      int written = audio_i2s_stream_write(pcm + position, (int)wanted);
      if (written <= 0 || (size_t)written > wanted) {
        error = ESP_FAIL;
        goto cleanup;
      }
      position += (size_t)written;
      if (progress != NULL)
        progress(position, repeats, context);
      if ((size_t)written != wanted) {
        error = ESP_FAIL;
        goto cleanup;
      }
    }
    if (repeats != UINT32_MAX)
      repeats++;
  } while (is_looping);
cleanup:
  if (has_stream) {
    bool has_reported_failure = false;
    while (true) {
      esp_err_t cleanup_error = audio_i2s_stream_stop_checked();
      if (cleanup_error == ESP_OK)
        break;
      if (!has_reported_failure) {
        ESP_LOGW(TAG, "Playback cleanup pending: %s", esp_err_to_name(cleanup_error));
        has_reported_failure = true;
      }
      vTaskDelay(pdMS_TO_TICKS(PLAYBACK_CLEANUP_DELAY_MS));
    }
  }
  if (has_power)
    power_manager_no_sleep_release();
  atomic_store(&s_active, false);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Recording playback failed: %s", esp_err_to_name(error));
    led_signal_error();
  }
  return error;
}
