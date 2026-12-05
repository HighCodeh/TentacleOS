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

#include "subghz_capture.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "SUBGHZ_CAPTURE";

_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "ISR counters must be lock free");

#define CAPTURE_MAX_SYMBOLS 4096U
#define CAPTURE_MAX_BLOCKS  64U

typedef struct {
  size_t count;
  uint32_t event_sequence;
  uint32_t arm_sequence;
  bool is_last;
} subghz_capture_metadata_t;
struct subghz_capture {
  rmt_symbol_word_t *symbols;
  subghz_capture_metadata_t *metadata;
  size_t max_symbols, depth;
  atomic_uint head, tail, high_water;
  atomic_int error;
  bool has_acquired;
};

esp_err_t subghz_capture_create(size_t max_symbols, size_t depth, subghz_capture_t **out_capture) {
  if (out_capture == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_capture = NULL;
  if (max_symbols == 0 || max_symbols > CAPTURE_MAX_SYMBOLS || depth == 0 ||
      depth > CAPTURE_MAX_BLOCKS || (depth & (depth - 1U)) != 0)
    return ESP_ERR_INVALID_ARG;
  subghz_capture_t *capture =
      heap_caps_calloc(1, sizeof(*capture), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (capture == NULL) {
    ESP_LOGE(TAG, "Cannot allocate capture control");
    return ESP_ERR_NO_MEM;
  }
  capture->metadata =
      heap_caps_calloc(depth, sizeof(*capture->metadata), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  capture->symbols = heap_caps_malloc(depth * max_symbols * sizeof(*capture->symbols),
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (capture->metadata == NULL || capture->symbols == NULL) {
    ESP_LOGE(TAG, "Cannot allocate capture metadata or payload");
    subghz_capture_destroy(capture);
    return ESP_ERR_NO_MEM;
  }
  capture->max_symbols = max_symbols;
  capture->depth = depth;
  *out_capture = capture;
  return ESP_OK;
}
esp_err_t subghz_capture_push_isr(subghz_capture_t *capture, const subghz_capture_block_t *block) {
  if (capture == NULL || block == NULL)
    return ESP_ERR_INVALID_ARG;
  const rmt_symbol_word_t *symbols = block->symbols;
  size_t count = block->count;
  esp_err_t error = atomic_load_explicit(&capture->error, memory_order_relaxed);
  if (error != ESP_OK)
    return error;
  if (count > capture->max_symbols || (count != 0 && symbols == NULL)) {
    atomic_store(&capture->error, ESP_ERR_INVALID_SIZE);
    return ESP_ERR_INVALID_SIZE;
  }
  unsigned head = atomic_load_explicit(&capture->head, memory_order_relaxed);
  unsigned tail = atomic_load_explicit(&capture->tail, memory_order_acquire);
  if (head - tail == capture->depth) {
    atomic_store(&capture->error, ESP_ERR_NO_MEM);
    return ESP_ERR_NO_MEM;
  }
  unsigned occupied = head - tail + 1U;
  if (occupied > atomic_load_explicit(&capture->high_water, memory_order_relaxed))
    atomic_store_explicit(&capture->high_water, occupied, memory_order_relaxed);
  size_t index = head % capture->depth;
  if (count != 0)
    memcpy(capture->symbols + index * capture->max_symbols, symbols, count * sizeof(*symbols));
  capture->metadata[index] = (subghz_capture_metadata_t){
      count, block->event_sequence, block->arm_sequence, block->is_last};
  atomic_store_explicit(&capture->head, head + 1U, memory_order_release);
  return ESP_OK;
}
bool subghz_capture_acquire(subghz_capture_t *capture, subghz_capture_block_t *out_block) {
  if (capture == NULL || out_block == NULL || capture->has_acquired)
    return false;
  unsigned tail = atomic_load_explicit(&capture->tail, memory_order_relaxed);
  if (tail == atomic_load_explicit(&capture->head, memory_order_acquire))
    return false;
  size_t index = tail % capture->depth;
  subghz_capture_metadata_t metadata = capture->metadata[index];
  *out_block = (subghz_capture_block_t){capture->symbols + index * capture->max_symbols,
                                        metadata.count,
                                        metadata.event_sequence,
                                        metadata.arm_sequence,
                                        metadata.is_last};
  capture->has_acquired = true;
  return true;
}
void subghz_capture_release(subghz_capture_t *capture) {
  if (capture != NULL && capture->has_acquired) {
    capture->has_acquired = false;
    atomic_fetch_add_explicit(&capture->tail, 1U, memory_order_release);
  }
}
esp_err_t subghz_capture_error(const subghz_capture_t *capture) {
  return capture == NULL ? ESP_ERR_INVALID_STATE : atomic_load(&capture->error);
}
size_t subghz_capture_queued(const subghz_capture_t *capture) {
  if (capture == NULL)
    return 0;
  unsigned tail = atomic_load_explicit(&capture->tail, memory_order_acquire);
  return atomic_load_explicit(&capture->head, memory_order_acquire) - tail;
}
size_t subghz_capture_high_water(const subghz_capture_t *capture) {
  return capture == NULL ? 0 : atomic_load(&capture->high_water);
}
void subghz_capture_reset_quiescent(subghz_capture_t *capture) {
  if (capture == NULL)
    return;
  capture->has_acquired = false;
  atomic_store(&capture->head, 0);
  atomic_store(&capture->tail, 0);
  atomic_store(&capture->error, ESP_OK);
  atomic_store(&capture->high_water, 0);
}
void subghz_capture_destroy(subghz_capture_t *capture) {
  if (capture == NULL)
    return;
  free(capture->symbols);
  free(capture->metadata);
  free(capture);
}
