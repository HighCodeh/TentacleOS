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

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/rmt_rx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct subghz_capture subghz_capture_t;
typedef struct {
  const rmt_symbol_word_t *symbols;
  size_t count;
  uint32_t event_sequence;
  uint32_t arm_sequence;
  bool is_last;
} subghz_capture_block_t;

// One ISR producer and one task consumer. Payload is bounded PSRAM; control is internal.
// This helper owns no radio/channel/task. The producer ISR must be allowed to access PSRAM.
esp_err_t subghz_capture_create(size_t max_symbols, size_t depth, subghz_capture_t **out_capture);
esp_err_t subghz_capture_push_isr(subghz_capture_t *capture, const subghz_capture_block_t *block);
// Returned symbols remain immutable until release. Only one acquired block at a time.
bool subghz_capture_acquire(subghz_capture_t *capture, subghz_capture_block_t *out_block);
void subghz_capture_release(subghz_capture_t *capture);
esp_err_t subghz_capture_error(const subghz_capture_t *capture);
size_t subghz_capture_queued(const subghz_capture_t *capture);
size_t subghz_capture_high_water(const subghz_capture_t *capture);
// Caller must stop callbacks and release the acquired block before reset or destroy.
void subghz_capture_reset_quiescent(subghz_capture_t *capture);
void subghz_capture_destroy(subghz_capture_t *capture);

#ifdef __cplusplus
}
#endif
