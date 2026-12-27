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

// Protocol algorithms adapted from Momentum/Flipper (GPL-3.0-or-later).
// Origin, revision and native changes: docs/rfid/README.md.

#include "rfid_protocol_internal.h"

#define BYTE_BITS          8U
#define WORD_BITS          32U
#define PAIR_BITS          2U
#define ZERO_PAIR          1U
#define ONE_PAIR           2U
#define PARITY_BIT         0x80U
#define DATA_BYTES         5U
#define PREAMBLE_BYTES     2U
#define FRAME_BYTES        (PREAMBLE_BYTES + DATA_BYTES * PAIR_BITS)
#define FRAME_BITS         (FRAME_BYTES * BYTE_BITS)
#define DATA_BLOCKS        (FRAME_BITS / WORD_BITS)
#define CONFIRMATIONS      3U
#define LOW_PERIOD_CYCLES  8U
#define HIGH_PERIOD_CYCLES 10U
#define BIT_CYCLES         50U
#define LOW_PERIOD_COUNT   6U
#define HIGH_PERIOD_COUNT  5U
#define TOLERANCE_US       20U

typedef struct {
  rfid_fsk_demod_t receiver;
  rfid_fsk_osc_t oscillator;
  size_t index;
  uint8_t frame[FRAME_BYTES + PREAMBLE_BYTES];
  uint8_t data[DATA_BYTES];
} rfid_fdxa_state_t;

static const char *TAG = "RFID_FDX_A";
static const uint8_t s_preamble[PREAMBLE_BYTES] = {0x55, 0x1D};

static void initialize(void *state);
static void reset(void *state);
static uint8_t *data(void *state);
static bool decode(rfid_fdxa_state_t *animal);
static bool feed(void *state, bool level, uint32_t duration_us);
static void rewind_period(void *state);
static bool encode(void *state);
static rfid_symbol_t next(void *state);
static bool program(void *state, rfid_program_plan_t *out_plan);

const rfid_protocol_ops_t rfid_ops_fdx_a = {
    .info = {.name = "FDX-A",
             .data_size = DATA_BYTES,
             .confirmations = CONFIRMATIONS,
             .has_ask = true},
    .state_size = sizeof(rfid_fdxa_state_t),
    .initialize = initialize,
    .reset = reset,
    .data = data,
    .feed = feed,
    .encode = encode,
    .next = next,
    .rewind_period = rewind_period,
    .program = program,
};

static void initialize(void *state) {
  rfid_fdxa_state_t *animal = state;
  rfid_fsk_osc_initialize(&animal->oscillator, LOW_PERIOD_CYCLES, HIGH_PERIOD_CYCLES, BIT_CYCLES);
  ESP_LOGD(TAG, "Initialized animal codec");
}

static void reset(void *state) {
  rfid_fdxa_state_t *animal = state;
  const rfid_fsk_config_t config = {
      .low_us = LOW_PERIOD_CYCLES * RFID_CARRIER_CYCLE_US - TOLERANCE_US,
      .high_us = HIGH_PERIOD_CYCLES * RFID_CARRIER_CYCLE_US + TOLERANCE_US,
      .low_count = LOW_PERIOD_COUNT,
      .high_count = HIGH_PERIOD_COUNT,
  };
  rfid_fsk_initialize(&animal->receiver, config);
  memset(animal->frame, 0, sizeof(animal->frame));
}

static uint8_t *data(void *state) {
  rfid_fdxa_state_t *animal = state;
  return animal->data;
}

static bool decode(rfid_fdxa_state_t *animal) {
  if (memcmp(animal->frame, s_preamble, PREAMBLE_BYTES) ||
      memcmp(animal->frame + FRAME_BYTES, s_preamble, PREAMBLE_BYTES))
    return false;

  // A bad pair or odd-parity failure must not replace the last valid animal record.
  uint8_t candidate[DATA_BYTES] = {0};
  size_t offset = PREAMBLE_BYTES * BYTE_BITS;
  for (size_t i = 0; i < DATA_BYTES; i++) {
    for (size_t bit = 0; bit < BYTE_BITS; bit++, offset += PAIR_BITS) {
      uint8_t pair = rfid_bits_get_bits(animal->frame, offset, PAIR_BITS);
      if (pair != ZERO_PAIR && pair != ONE_PAIR)
        return false;
      candidate[i] = (uint8_t)((candidate[i] << 1U) | (pair == ONE_PAIR));
    }
    if (rfid_bits_test_parity_32(candidate[i], RFID_PARITY_ODD))
      return false;
  }
  memcpy(animal->data, candidate, sizeof(candidate));
  return true;
}

static bool feed(void *state, bool level, uint32_t duration_us) {
  rfid_fdxa_state_t *animal = state;
  rfid_fsk_result_t result;
  rfid_fsk_feed(&animal->receiver, level, duration_us, &result);
  bool has_record = false;
  for (uint32_t i = 0; i < result.count; i++) {
    rfid_bits_push_bit(animal->frame, sizeof(animal->frame), result.value);
    if (decode(animal))
      has_record = true;
  }
  return has_record;
}

static void rewind_period(void *state) {
  rfid_fdxa_state_t *animal = state;
  // At a steady boundary the last oscillation carries into the first low preamble bit.
  animal->index = FRAME_BITS - 1U;
  bool last = rfid_bits_get_bit(animal->frame, animal->index);
  rfid_fsk_osc_reset(&animal->oscillator);
  animal->oscillator.phase = BIT_CYCLES + LOW_PERIOD_CYCLES - animal->oscillator.periods[last];
}

static bool encode(void *state) {
  rfid_fdxa_state_t *animal = state;
  memcpy(animal->frame, s_preamble, PREAMBLE_BYTES);
  size_t offset = PREAMBLE_BYTES * BYTE_BITS;
  for (size_t i = 0; i < DATA_BYTES * BYTE_BITS; i++, offset += PAIR_BITS) {
    uint8_t pair = rfid_bits_get_bit(animal->data, i) ? ONE_PAIR : ZERO_PAIR;
    rfid_bits_set_bits(animal->frame, offset, pair, PAIR_BITS);
  }
  animal->index = 0;
  rfid_fsk_osc_reset(&animal->oscillator);
  return true;
}

static rfid_symbol_t next(void *state) {
  rfid_fdxa_state_t *animal = state;
  bool bit = rfid_bits_get_bit(animal->frame, animal->index);
  rfid_symbol_t value;
  if (rfid_fsk_osc_next_half(&animal->oscillator, bit, &value.level, &value.cycles)) {
    rfid_bits_increment_index(animal->index, FRAME_BITS);
  }
  return value;
}

static bool program(void *state, rfid_program_plan_t *out_plan) {
  if (out_plan->target != RFID_PROGRAM_T5577)
    return false;
  rfid_fdxa_state_t *animal = state;
  for (size_t i = 0; i < DATA_BYTES; i++) {
    if (rfid_bits_test_parity_32(animal->data[i], RFID_PARITY_ODD))
      animal->data[i] ^= PARITY_BIT;
  }
  encode(animal);
  out_plan->t5577.block[0] = RFID_T5577_MODULATION_FSK2a | RFID_T5577_BITRATE_RF_50 |
                             (DATA_BLOCKS << RFID_T5577_MAXBLOCK_SHIFT);
  for (size_t i = 0; i < DATA_BLOCKS; i++) {
    out_plan->t5577.block[i + 1U] = rfid_bits_get_bits_32(animal->frame, i * WORD_BITS, WORD_BITS);
  }
  out_plan->t5577.count = DATA_BLOCKS + 1U;
  return true;
}
