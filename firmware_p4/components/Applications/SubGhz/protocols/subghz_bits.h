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

// Protocol logic adapted from RogueMaster / Flipper Zero contributors (GPLv3).
// Upstream 4670a4cbe84a, lib/subghz/blocks and lib/toolbox.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and codecs/LICENSE.

#ifndef SUBGHZ_BITS_H
#define SUBGHZ_BITS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "subghz_workspace.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUBGHZ_REQUIRE(condition) \
  do {                            \
    if (!(condition))             \
      subghz_workspace_fault();   \
  } while (0)
#define SUBGHZ_BIT(value, bit) (((value) >> (bit)) & 1U)
#define SUBGHZ_WRITE_BIT(value, bit, set)                   \
  do {                                                      \
    __typeof__(value) mask = (__typeof__(value))1 << (bit); \
    (value) = (set) ? (value) | mask : (value) & ~mask;     \
  } while (0)
#define DURATION_DIFF(x, y) (((x) < (y)) ? ((y) - (x)) : ((x) - (y)))

typedef struct {
  uint32_t parser_step;
  uint32_t te_last;
  uint64_t decode_data;
  uint8_t decode_count_bit;
} subghz_parser_t;

typedef enum {
  SUBGHZ_PULSE_END,
  SUBGHZ_PULSE_LOW,
  SUBGHZ_PULSE_HIGH,
} subghz_level_t;

typedef struct {
  uint32_t duration : 30;
  uint32_t level : 2;
} subghz_pulse_t;

typedef struct {
  bool is_running;
  uint32_t repeat;
  size_t front;
  size_t size_upload;
  subghz_pulse_t *upload;
} subghz_waveform_t;

static inline subghz_pulse_t subghz_pulse_make(bool high, uint32_t duration) {
  return (subghz_pulse_t){.duration = duration,
                          .level = high ? SUBGHZ_PULSE_HIGH : SUBGHZ_PULSE_LOW};
}

static inline subghz_pulse_t subghz_pulse_end(void) {
  return (subghz_pulse_t){.level = SUBGHZ_PULSE_END};
}

static inline bool subghz_pulse_high(subghz_pulse_t pulse) {
  return pulse.level == SUBGHZ_PULSE_HIGH;
}

typedef enum {
  SUBGHZ_MANCHESTER_EVENT_SHORT_LOW = 0,
  SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH = 2,
  SUBGHZ_MANCHESTER_EVENT_LONG_LOW = 4,
  SUBGHZ_MANCHESTER_EVENT_LONG_HIGH = 6,
  SUBGHZ_MANCHESTER_EVENT_RESET = 8
} subghz_manchester_event_t;

typedef enum {
  SUBGHZ_MANCHESTER_STATE_START1 = 0,
  SUBGHZ_MANCHESTER_STATE_MID1 = 1,
  SUBGHZ_MANCHESTER_STATE_MID0 = 2,
  SUBGHZ_MANCHESTER_STATE_START0 = 3
} subghz_manchester_state_t;

bool subghz_manchester_advance(subghz_manchester_state_t state,
                               subghz_manchester_event_t event,
                               subghz_manchester_state_t *next_state,
                               bool *data);

typedef struct {
  bool prev_bit;
  uint8_t step;
} subghz_manchester_encoder_state_t;

typedef enum {
  SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_LOW = 0b00,
  SUBGHZ_MANCHESTER_ENCODER_RESULT_LONG_LOW = 0b01,
  SUBGHZ_MANCHESTER_ENCODER_RESULT_LONG_HIGH = 0b10,
  SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_HIGH = 0b11,
} subghz_manchester_encoder_result_t;

void subghz_manchester_encoder_reset(subghz_manchester_encoder_state_t *state);

bool subghz_manchester_encoder_advance(subghz_manchester_encoder_state_t *state,
                                       const bool curr_bit,
                                       subghz_manchester_encoder_result_t *result);

subghz_manchester_encoder_result_t
subghz_manchester_encoder_finish(subghz_manchester_encoder_state_t *state);

void subghz_bits_add_bit(subghz_parser_t *decoder, uint8_t bit);
uint64_t subghz_bits_reverse_key(uint64_t key, uint8_t bit_count);
uint8_t subghz_bits_get_parity(uint64_t key, uint8_t bit_count);
uint8_t subghz_bits_crc8(uint8_t const message[], size_t size, uint8_t polynomial, uint8_t init);
uint8_t subghz_bits_crc8le(uint8_t const message[], size_t size, uint8_t polynomial, uint8_t init);
uint8_t subghz_bits_xor_bytes(uint8_t const message[], size_t size);
void subghz_bits_set_bit_array(bool bit_value,
                               uint8_t data_array[],
                               size_t set_index_bit,
                               size_t max_size_array);
bool subghz_bits_get_bit_array(uint8_t data_array[], size_t read_index_bit);
size_t subghz_bits_pack(uint8_t data_array[],
                        size_t count_bit_data_array,
                        subghz_waveform_t *wave,
                        uint32_t duration_bit);

#ifdef __cplusplus
}
#endif

#endif
