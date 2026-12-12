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

#include "mic_recording_buffer.h"

#include <stdatomic.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "mic_recording_codec.h"

#define BUFFER_ACQUIRED 1U
#define BUFFER_RETIRED  2U

struct mic_recording_buffer {
  atomic_uint state;
  int16_t *samples;
  size_t count;
};

static const char *TAG = "MIC_RECORDING_BUFFER";
static void destroy(mic_recording_buffer_t *buffer);

esp_err_t mic_recording_buffer_create(mic_recording_buffer_t **out_buffer) {
  if (out_buffer == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_buffer = NULL;
  mic_recording_buffer_t *buffer =
      heap_caps_calloc(1, sizeof(*buffer), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (buffer == NULL)
    goto cleanup;
  atomic_init(&buffer->state, 0);
  buffer->samples = heap_caps_malloc(MIC_RECORDING_CODEC_MAX_SAMPLES * sizeof(*buffer->samples),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer->samples == NULL)
    goto cleanup;
  *out_buffer = buffer;
  return ESP_OK;
cleanup:
  ESP_LOGE(TAG, "Cannot allocate recording buffer");
  if (buffer != NULL)
    destroy(buffer);
  return ESP_ERR_NO_MEM;
}

esp_err_t mic_recording_buffer_acquire(mic_recording_buffer_t *buffer) {
  if (buffer == NULL)
    return ESP_ERR_INVALID_ARG;
  unsigned expected = 0;
  return atomic_compare_exchange_strong(&buffer->state, &expected, BUFFER_ACQUIRED)
             ? ESP_OK
             : ESP_ERR_INVALID_STATE;
}

int16_t *mic_recording_buffer_samples(mic_recording_buffer_t *buffer) {
  return buffer == NULL ? NULL : buffer->samples;
}

size_t mic_recording_buffer_count(const mic_recording_buffer_t *buffer) {
  return buffer == NULL ? 0 : buffer->count;
}

esp_err_t mic_recording_buffer_set_count(mic_recording_buffer_t *buffer, size_t count) {
  if (buffer == NULL || count > MIC_RECORDING_CODEC_MAX_SAMPLES)
    return ESP_ERR_INVALID_ARG;
  buffer->count = count;
  return ESP_OK;
}

bool mic_recording_buffer_is_retired(const mic_recording_buffer_t *buffer) {
  return buffer != NULL && (atomic_load(&buffer->state) & BUFFER_RETIRED) != 0;
}

void mic_recording_buffer_release(mic_recording_buffer_t *buffer) {
  if (buffer == NULL)
    return;
  unsigned previous = atomic_fetch_and(&buffer->state, ~BUFFER_ACQUIRED);
  if ((previous & BUFFER_RETIRED) != 0)
    destroy(buffer);
}

void mic_recording_buffer_retire(mic_recording_buffer_t *buffer) {
  if (buffer == NULL)
    return;
  unsigned previous = atomic_fetch_or(&buffer->state, BUFFER_RETIRED);
  if ((previous & BUFFER_ACQUIRED) == 0)
    destroy(buffer);
}

static void destroy(mic_recording_buffer_t *buffer) {
  free(buffer->samples);
  free(buffer);
}
