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

static const char *TAG = "RFID_GPROXII";

#define GPROXII_PREAMBLE_BIT_SIZE (6)
#define GPROXII_ENCODED_BIT_SIZE  (90)
#define GPROXII_ENCODED_BYTE_FULL_SIZE \
  (((GPROXII_PREAMBLE_BIT_SIZE + GPROXII_ENCODED_BIT_SIZE) / 8))

#define GPROXII_DATA_SIZE (12)

#define GPROXII_SHORT_TIME  (256)
#define GPROXII_LONG_TIME   (512)
#define GPROXII_JITTER_TIME (120)

#define GPROXII_SHORT_TIME_LOW  (GPROXII_SHORT_TIME - GPROXII_JITTER_TIME)
#define GPROXII_SHORT_TIME_HIGH (GPROXII_SHORT_TIME + GPROXII_JITTER_TIME)
#define GPROXII_LONG_TIME_LOW   (GPROXII_LONG_TIME - GPROXII_JITTER_TIME)
#define GPROXII_LONG_TIME_HIGH  (GPROXII_LONG_TIME + GPROXII_JITTER_TIME)

typedef struct {
  bool last_short;
  bool last_level;
  size_t encoded_index;
  uint8_t decoded_data[GPROXII_ENCODED_BYTE_FULL_SIZE];
  uint8_t data[GPROXII_ENCODED_BYTE_FULL_SIZE];
} rfid_gprox_ii_state_t;

static uint8_t *get_data(rfid_gprox_ii_state_t *protocol);
static bool wiegand_check(uint64_t fc_and_card, bool even_parity, bool odd_parity, int card_len);
static void decoder_start(rfid_gprox_ii_state_t *protocol);
static bool can_be_decoded(rfid_gprox_ii_state_t *protocol);
static bool decoder_feed(rfid_gprox_ii_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_gprox_ii_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_gprox_ii_state_t *protocol);
static bool write_data(rfid_gprox_ii_state_t *protocol, void *data);
static void initialize_gproxii(void *context);

static uint8_t *get_data(rfid_gprox_ii_state_t *protocol) {
  return protocol->data;
}

static bool wiegand_check(uint64_t fc_and_card, bool even_parity, bool odd_parity, int card_len) {
  uint8_t even_parity_sum = 0;
  uint8_t odd_parity_sum = 1;
  switch (card_len) {
    case 26:
      for (int8_t i = 12; i < 24; i++) {
        if (((fc_and_card >> i) & 1) == 1) {
          even_parity_sum++;
        }
      }
      if (even_parity_sum % 2 != even_parity)
        return false;

      for (int8_t i = 0; i < 12; i++) {
        if (((fc_and_card >> i) & 1) == 1) {
          odd_parity_sum++;
        }
      }
      if (odd_parity_sum % 2 != odd_parity)
        return false;
      break;
    case 36:
      for (int8_t i = 17; i < 34; i++) {
        if (((fc_and_card >> i) & 1) == 1) {
          even_parity_sum++;
        }
      }
      if (even_parity_sum % 2 != even_parity)
        return false;

      for (int8_t i = 0; i < 17; i++) {
        if (((fc_and_card >> i) & 1) == 1) {
          odd_parity_sum++;
        }
      }
      if (odd_parity_sum % 2 != odd_parity)
        return false;
      break;
    default:
      return false;
  }
  return true;
}

static void decoder_start(rfid_gprox_ii_state_t *protocol) {
  memset(protocol->data, 0, GPROXII_ENCODED_BYTE_FULL_SIZE);
  memset(protocol->decoded_data, 0, GPROXII_DATA_SIZE);
  protocol->last_short = false;
}

static bool can_be_decoded(rfid_gprox_ii_state_t *protocol) {
  if (rfid_bits_get_bits(protocol->data, 0, 6) != 0b111110)
    return false;

  if (!rfid_bits_test_parity(
          protocol->data, (rfid_bits_span_t){6, GPROXII_ENCODED_BIT_SIZE}, RFID_MARKER_ZERO, 5)) {
    return false;
  }

  rfid_bits_copy(
      protocol->decoded_data, 0, protocol->data, (rfid_bits_span_t){6, GPROXII_ENCODED_BIT_SIZE});

  rfid_bits_remove_bit_every_nth(protocol->decoded_data, 0, GPROXII_ENCODED_BIT_SIZE, 5);

  for (int i = 0; i < 9; i++) {
    protocol->decoded_data[i] = rfid_bits_reverse_8_fast(protocol->decoded_data[i]);
  }

  for (int i = 1; i < 9; i++) {
    protocol->decoded_data[i] = protocol->decoded_data[0] ^ protocol->decoded_data[i];
  }

  int card_len = rfid_bits_get_bits(protocol->decoded_data, 8, 6);

  if (card_len == 26) {
    uint64_t fc_and_card = rfid_bits_get_bits_64(protocol->decoded_data, 33, 24);
    bool even_parity = rfid_bits_get_bits(protocol->decoded_data, 32, 1);
    bool odd_parity = rfid_bits_get_bits(protocol->decoded_data, 57, 1);
    if (!wiegand_check(fc_and_card, even_parity, odd_parity, card_len))
      return false;
  } else if (card_len == 36) {
    uint64_t fc_and_card = rfid_bits_get_bits_64(protocol->decoded_data, 33, 34);
    uint8_t even_parity = rfid_bits_get_bits(protocol->decoded_data, 32, 1);
    uint8_t odd_parity = rfid_bits_get_bits(protocol->decoded_data, 67, 1);
    if (!wiegand_check(fc_and_card, even_parity, odd_parity, card_len))
      return false;
  } else {
    return false;
  }

  return true;
}

static bool decoder_feed(rfid_gprox_ii_state_t *protocol, bool level, uint32_t duration) {
  RFID_UNUSED(level);
  bool pushed = false;

  if (duration >= GPROXII_SHORT_TIME_LOW && duration <= GPROXII_SHORT_TIME_HIGH) {
    if (protocol->last_short == false) {
      protocol->last_short = true;
    } else {
      pushed = true;
      rfid_bits_push_bit(protocol->data, GPROXII_ENCODED_BYTE_FULL_SIZE, true);
      protocol->last_short = false;
    }
  } else if (duration >= GPROXII_LONG_TIME_LOW && duration <= GPROXII_LONG_TIME_HIGH) {
    if (protocol->last_short == false) {
      pushed = true;
      rfid_bits_push_bit(protocol->data, GPROXII_ENCODED_BYTE_FULL_SIZE, false);
    } else {
      protocol->last_short = false;
    }
  } else {
    protocol->last_short = false;
  }

  if (pushed && can_be_decoded(protocol)) {
    return true;
  }

  return false;
}

static bool encoder_start(rfid_gprox_ii_state_t *protocol) {
  protocol->encoded_index = 0;
  protocol->last_short = false;
  protocol->last_level = false;
  return true;
}

static rfid_symbol_t encoder_yield(rfid_gprox_ii_state_t *protocol) {
  uint32_t duration;
  protocol->last_level = !protocol->last_level;

  bool bit = rfid_bits_get_bit(protocol->data, protocol->encoded_index);

  if (bit) {
    duration = GPROXII_SHORT_TIME / 8;
    if (protocol->last_short) {
      rfid_bits_increment_index(protocol->encoded_index, 96);
      protocol->last_short = false;
    } else {
      protocol->last_short = true;
    }
  } else {
    duration = GPROXII_LONG_TIME / 8;
    rfid_bits_increment_index(protocol->encoded_index, 96);
  }
  return rfid_symbol_make(protocol->last_level, duration);
}

static bool write_data(rfid_gprox_ii_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_BIPHASE | RFID_T5577_BITRATE_RF_64 | (3 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->data, 64, 32);
    request->t5577.count = 4;
    result = true;
  } else if (request->target == RFID_PROGRAM_EM4305) {
    request->em4305.word[4] = (RFID_EM4305_MODULATION_BIPHASE | RFID_EM4305_SET_BITRATE(64) |
                               (7 << RFID_EM4305_MAXBLOCK_SHIFT));
    uint32_t encoded_data_reversed[3] = {0};
    for (uint8_t i = 0; i < 96; i++) {
      encoded_data_reversed[i / 32] =
          (encoded_data_reversed[i / 32] << 1) | (rfid_bits_get_bit(protocol->data, (95 - i)) & 1);
      encoded_data_reversed[i / 32] ^= 1;
    }
    request->em4305.word[5] = encoded_data_reversed[2];
    request->em4305.word[6] = encoded_data_reversed[1];
    request->em4305.word[7] = encoded_data_reversed[0];
    request->em4305.mask = 0xF0;
    result = true;
  }
  return result;
}

static void initialize_gproxii(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_gproxii(void *state) {
  decoder_start((rfid_gprox_ii_state_t *)state);
}
static bool feed_gproxii(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_gprox_ii_state_t *)state, level, duration);
}
static uint8_t *data_gproxii(void *state) {
  return get_data((rfid_gprox_ii_state_t *)state);
}
static bool encode_gproxii(void *state) {
  return encoder_start((rfid_gprox_ii_state_t *)state);
}
static rfid_symbol_t next_gproxii(void *state) {
  return encoder_yield((rfid_gprox_ii_state_t *)state);
}
static bool program_gproxii(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_gprox_ii_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_gproxii = {
    .info = {.name = "GProxII",
             .data_size = GPROXII_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_gprox_ii_state_t),
    .initialize = initialize_gproxii,
    .reset = reset_gproxii,
    .feed = feed_gproxii,
    .data = data_gproxii,
    .encode = encode_gproxii,
    .next = next_gproxii,
    .program = program_gproxii,
};
