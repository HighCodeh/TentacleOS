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

#include "mic_recording_capture.h"

#include <math.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio_i2s.h"
#include "mic_recording_codec.h"
#include "power_manager.h"

#define CAPTURE_CHUNK_SAMPLES    512U
#define CAPTURE_READ_RETRIES     3U
#define CAPTURE_CLEANUP_DELAY_MS 100U

static const char *TAG = "MIC_RECORDING_CAPTURE";
static atomic_bool s_active;

esp_err_t mic_recording_capture_run(const void *owner,
                                    int16_t *pcm,
                                    size_t capacity,
                                    int32_t target,
                                    mic_recording_capture_cancel_cb_t cancel,
                                    mic_recording_capture_level_cb_t level,
                                    void *context,
                                    size_t *out_captured) {
  if (out_captured != NULL)
    *out_captured = 0;
  if (owner == NULL || pcm == NULL || out_captured == NULL || capacity == 0 ||
      capacity > MIC_RECORDING_CODEC_MAX_SAMPLES || target < MIC_RECORDING_CODEC_TARGET_MIN ||
      target > MIC_RECORDING_CODEC_TARGET_MAX)
    return ESP_ERR_INVALID_ARG;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_active, &expected, true))
    return ESP_ERR_INVALID_STATE;
  bool has_power = false, has_attempted_start = false;
  size_t captured = 0;
  uint32_t failures = 0;
  esp_err_t error = ESP_OK;
  if (cancel != NULL && cancel(context))
    goto cleanup;
  error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  has_power = true;
  has_attempted_start = true;
  error = audio_i2s_mic_session_start(owner, MIC_RECORDING_CODEC_RATE);
  if (error != ESP_OK)
    goto cleanup;
  while (captured < capacity && (cancel == NULL || !cancel(context))) {
    size_t wanted = capacity - captured;
    if (wanted > CAPTURE_CHUNK_SAMPLES)
      wanted = CAPTURE_CHUNK_SAMPLES;
    int received = audio_i2s_mic_session_read(owner, pcm + captured, (int)wanted);
    if (received <= 0 || (size_t)received > wanted) {
      if (++failures >= CAPTURE_READ_RETRIES) {
        error = ESP_ERR_TIMEOUT;
        break;
      }
      vTaskDelay(1);
      continue;
    }
    failures = 0;
    if (level != NULL) {
      int32_t peak = 0;
      uint64_t squares = 0;
      for (int index = 0; index < received; index++) {
        int32_t sample = pcm[captured + (size_t)index];
        int32_t magnitude = sample < 0 ? -sample : sample;
        if (magnitude > peak)
          peak = magnitude;
        squares += (uint64_t)((int64_t)sample * sample);
      }
      level(peak, (int32_t)sqrt((double)(squares / (uint32_t)received)), context);
    }
    captured += (size_t)received;
  }
cleanup:
  if (has_attempted_start) {
    bool has_reported_failure = false;
    while (true) {
      esp_err_t cleanup_error = audio_i2s_mic_session_stop(owner);
      if (cleanup_error == ESP_OK || cleanup_error == ESP_ERR_NOT_FOUND)
        break;
      if (!has_reported_failure) {
        ESP_LOGW(TAG, "Microphone cleanup pending: %s", esp_err_to_name(cleanup_error));
        has_reported_failure = true;
      }
      vTaskDelay(pdMS_TO_TICKS(CAPTURE_CLEANUP_DELAY_MS));
    }
  }
  if (captured != 0) {
    esp_err_t normalize_error = mic_recording_codec_normalize(pcm, captured, target);
    if (normalize_error != ESP_OK) {
      captured = 0;
      error = normalize_error;
    }
  }
  *out_captured = captured;
  if (has_power)
    power_manager_no_sleep_release();
  atomic_store(&s_active, false);
  if (error != ESP_OK)
    ESP_LOGE(TAG, "Recording failed: %s", esp_err_to_name(error));
  return error;
}
