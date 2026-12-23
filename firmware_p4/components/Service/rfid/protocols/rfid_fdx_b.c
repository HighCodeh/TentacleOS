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

#define BYTE_BITS       8U
#define WORD_BITS       32U
#define FRAME_BITS      128U
#define FRAME_BYTES     (FRAME_BITS / BYTE_BITS)
#define PREAMBLE_BITS   11U
#define PREAMBLE_VALUE  (1U << (PREAMBLE_BITS - 1U))
#define LOOKAHEAD_BYTES ((PREAMBLE_BITS + BYTE_BITS - 1U) / BYTE_BITS)
#define GROUP_BITS      (BYTE_BITS + 1U)
#define BASE_BYTES      8U
#define CRC_BYTES       2U
#define EXTRA_BYTES     3U
#define DATA_BYTES      (BASE_BYTES + EXTRA_BYTES)
#define GROUP_COUNT     (DATA_BYTES + CRC_BYTES)
#define CRC_POLYNOMIAL  0x1021U
#define CONFIRMATIONS   3U
#define SHORT_US        128U
#define LONG_US         256U
#define TOLERANCE_US    60U
#define FRAME_WORDS     (FRAME_BITS / WORD_BITS)
#define CONFIG_WORD     (RFID_EM4305_FIRST_USER_BLOCK - 1U)
#define LAST_WORD       (CONFIG_WORD + FRAME_WORDS)
#define BIT_RATE        (LONG_US / RFID_CARRIER_CYCLE_US)

_Static_assert(PREAMBLE_BITS + GROUP_COUNT * GROUP_BITS == FRAME_BITS, "FDX-B frame size");

typedef struct {
  uint8_t frame[FRAME_BYTES + LOOKAHEAD_BYTES];
  uint8_t data[DATA_BYTES];
  uint8_t index;
  bool has_half;
  bool is_high;
} rfid_fdxb_state_t;

static const char *TAG = "RFID_FDX_B";
static const rfid_bits_crc_config_t s_crc = {.polynomial = CRC_POLYNOMIAL};

static void initialize(void *state);
static void reset(void *state);
static uint8_t *data(void *state);
static size_t group_start(size_t group);
static bool decode(rfid_fdxb_state_t *animal);
static bool feed(void *state, bool level, uint32_t duration_us);
static void rewind_period(void *state);
static bool encode(void *state);
static rfid_symbol_t next(void *state);
static bool program(void *state, rfid_program_plan_t *out_plan);

const rfid_protocol_ops_t rfid_ops_fdx_b = {
    .info = {.name = "FDX-B",
             .data_size = DATA_BYTES,
             .confirmations = CONFIRMATIONS,
             .has_ask = true},
    .state_size = sizeof(rfid_fdxb_state_t),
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
  rfid_fdxb_state_t *animal = state;
  *animal = (rfid_fdxb_state_t){0};
  ESP_LOGD(TAG, "Initialized animal codec");
}

static void reset(void *state) {
  rfid_fdxb_state_t *animal = state;
  memset(animal->frame, 0, sizeof(animal->frame));
  animal->has_half = false;
}

static uint8_t *data(void *state) {
  rfid_fdxb_state_t *animal = state;
  return animal->data;
}

static size_t group_start(size_t group) {
  return PREAMBLE_BITS + group * GROUP_BITS;
}

static bool decode(rfid_fdxb_state_t *animal) {
  const uint8_t *frame = animal->frame;
  if (rfid_bits_get_bits_16(frame, 0, PREAMBLE_BITS) != PREAMBLE_VALUE ||
      rfid_bits_get_bits_16(frame, FRAME_BITS, PREAMBLE_BITS) != PREAMBLE_VALUE)
    return false;

  uint8_t groups[GROUP_COUNT];
  for (size_t i = 0; i < GROUP_COUNT; i++) {
    size_t start = group_start(i);
    if (!rfid_bits_get_bit(frame, start))
      return false;
    groups[i] = rfid_bits_get_bits(frame, start + 1U, BYTE_BITS);
  }
  // The check covers the base record only.
  uint16_t expected = (uint16_t)rfid_bits_bytes_to_num_be(groups + BASE_BYTES, CRC_BYTES);
  if (rfid_bits_crc16(groups, BASE_BYTES, s_crc) != expected)
    return false;
  memcpy(animal->data, groups, BASE_BYTES);
  memcpy(animal->data + BASE_BYTES, groups + BASE_BYTES + CRC_BYTES, EXTRA_BYTES);
  // The lookahead belongs to this validation. Consecutive confirmations need a fresh preamble.
  reset(animal);
  return true;
}

static bool feed(void *state, bool level, uint32_t duration_us) {
  RFID_UNUSED(level);
  rfid_fdxb_state_t *animal = state;
  bool is_long = duration_us >= LONG_US - TOLERANCE_US && duration_us <= LONG_US + TOLERANCE_US;
  bool is_short = duration_us >= SHORT_US - TOLERANCE_US && duration_us <= SHORT_US + TOLERANCE_US;
  bool has_bit = animal->has_half ? is_short : is_long;
  animal->has_half = is_short && !animal->has_half;
  if (!has_bit)
    return false;
  rfid_bits_push_bit(animal->frame, sizeof(animal->frame), is_long);
  return decode(animal);
}

static void rewind_period(void *state) {
  rfid_fdxb_state_t *animal = state;
  animal->index = 0;
  animal->has_half = false;
  animal->is_high = false;
}

static bool encode(void *state) {
  rfid_fdxb_state_t *animal = state;
  uint8_t groups[GROUP_COUNT];
  memcpy(groups, animal->data, BASE_BYTES);
  uint16_t crc = rfid_bits_crc16(animal->data, BASE_BYTES, s_crc);
  rfid_bits_num_to_bytes_be(crc, CRC_BYTES, groups + BASE_BYTES);
  memcpy(groups + BASE_BYTES + CRC_BYTES, animal->data + BASE_BYTES, EXTRA_BYTES);

  memset(animal->frame, 0, sizeof(animal->frame));
  rfid_bits_set_bit(animal->frame, 0, true);
  for (size_t i = 0; i < GROUP_COUNT; i++) {
    size_t start = group_start(i);
    rfid_bits_set_bit(animal->frame, start, true);
    rfid_bits_set_bits(animal->frame, start + 1U, groups[i], BYTE_BITS);
  }
  rewind_period(animal);
  return true;
}

static rfid_symbol_t next(void *state) {
  rfid_fdxb_state_t *animal = state;
  bool bit = rfid_bits_get_bit(animal->frame, animal->index);
  animal->is_high = !animal->is_high;
  animal->has_half = !bit && !animal->has_half;
  if (!animal->has_half)
    rfid_bits_increment_index(animal->index, FRAME_BITS);
  uint32_t duration_us = bit ? LONG_US : SHORT_US;
  return rfid_symbol_make(animal->is_high, duration_us / RFID_CARRIER_CYCLE_US);
}

static bool program(void *state, rfid_program_plan_t *out_plan) {
  rfid_fdxb_state_t *animal = state;
  encode(animal);
  if (out_plan->target == RFID_PROGRAM_T5577) {
    out_plan->t5577.block[0] = RFID_T5577_MODULATION_DIPHASE | RFID_T5577_BITRATE_RF_32 |
                               (FRAME_WORDS << RFID_T5577_MAXBLOCK_SHIFT);
    for (size_t i = 0; i < FRAME_WORDS; i++) {
      out_plan->t5577.block[i + 1U] =
          rfid_bits_get_bits_32(animal->frame, i * WORD_BITS, WORD_BITS);
    }
    out_plan->t5577.count = FRAME_WORDS + 1U;
    return true;
  }
  if (out_plan->target != RFID_PROGRAM_EM4305)
    return false;
  out_plan->em4305.word[CONFIG_WORD] = RFID_EM4305_MODULATION_BIPHASE |
                                       RFID_EM4305_SET_BITRATE(BIT_RATE) |
                                       (LAST_WORD << RFID_EM4305_MAXBLOCK_SHIFT);
  out_plan->em4305.mask = (1U << (LAST_WORD + 1U)) - (1U << CONFIG_WORD);
  for (size_t i = 0; i < FRAME_WORDS; i++) {
    size_t offset = i * WORD_BITS;
    rfid_bits_reverse_bits(animal->frame, offset, WORD_BITS);
    out_plan->em4305.word[RFID_EM4305_FIRST_USER_BLOCK + i] =
        rfid_bits_get_bits_32(animal->frame, offset, WORD_BITS);
  }
  return true;
}
