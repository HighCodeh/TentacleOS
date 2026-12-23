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

static const char *TAG = "RFID_JABLOTRON";

#define JABLOTRON_ENCODED_BIT_SIZE   (64)
#define JABLOTRON_ENCODED_BYTE_SIZE  (((JABLOTRON_ENCODED_BIT_SIZE) / 8))
#define JABLOTRON_PREAMBLE_BIT_SIZE  (16)
#define JABLOTRON_PREAMBLE_BYTE_SIZE (2)
#define JABLOTRON_ENCODED_BYTE_FULL_SIZE \
  (JABLOTRON_ENCODED_BYTE_SIZE + JABLOTRON_PREAMBLE_BYTE_SIZE)

#define JABLOTRON_DECODED_DATA_SIZE (5)

#define JABLOTRON_SHORT_TIME  (256)
#define JABLOTRON_LONG_TIME   (512)
#define JABLOTRON_JITTER_TIME (120)

#define JABLOTRON_SHORT_TIME_LOW  (JABLOTRON_SHORT_TIME - JABLOTRON_JITTER_TIME)
#define JABLOTRON_SHORT_TIME_HIGH (JABLOTRON_SHORT_TIME + JABLOTRON_JITTER_TIME)
#define JABLOTRON_LONG_TIME_LOW   (JABLOTRON_LONG_TIME - JABLOTRON_JITTER_TIME)
#define JABLOTRON_LONG_TIME_HIGH  (JABLOTRON_LONG_TIME + JABLOTRON_JITTER_TIME)

typedef struct {
  bool last_short;
  bool last_level;
  size_t encoded_index;
  uint8_t encoded_data[JABLOTRON_ENCODED_BYTE_FULL_SIZE];
  uint8_t data[JABLOTRON_DECODED_DATA_SIZE];
} rfid_jablotron_state_t;

static uint8_t *get_data(rfid_jablotron_state_t *proto);
static void decoder_start(rfid_jablotron_state_t *protocol);
static uint8_t compute_checksum(uint8_t *bits);
static bool can_be_decoded(rfid_jablotron_state_t *protocol);
static void decode(rfid_jablotron_state_t *protocol);
static bool decoder_feed(rfid_jablotron_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_jablotron_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_jablotron_state_t *protocol);
static bool write_data(rfid_jablotron_state_t *protocol, void *data);
static void initialize_jablotron(void *context);

static uint8_t *get_data(rfid_jablotron_state_t *proto) {
  return proto->data;
}

static void decoder_start(rfid_jablotron_state_t *protocol) {
  memset(protocol->encoded_data, 0, JABLOTRON_ENCODED_BYTE_FULL_SIZE);
  protocol->last_short = false;
}

static uint8_t compute_checksum(uint8_t *bits) {
  uint8_t chksum = 0;
  for (uint8_t i = 16; i < 56; i += 8) {
    chksum += rfid_bits_get_bits(bits, i, 8);
  }
  chksum ^= 0x3A;
  return chksum;
}

static bool can_be_decoded(rfid_jablotron_state_t *protocol) {
  if (rfid_bits_get_bits_16(protocol->encoded_data, 0, 16) != 0b1111111111111111)
    return false;

  if (rfid_bits_get_bits_16(protocol->encoded_data, 64, 16) != 0b1111111111111111)
    return false;

  uint8_t checksum = rfid_bits_get_bits(protocol->encoded_data, 56, 8);
  if (checksum != compute_checksum(protocol->encoded_data))
    return false;

  return true;
}

static void decode(rfid_jablotron_state_t *protocol) {
  rfid_bits_copy(protocol->data, 0, protocol->encoded_data, (rfid_bits_span_t){16, 40});
}

static bool decoder_feed(rfid_jablotron_state_t *protocol, bool level, uint32_t duration) {
  RFID_UNUSED(level);
  bool pushed = false;

  if (duration >= JABLOTRON_SHORT_TIME_LOW && duration <= JABLOTRON_SHORT_TIME_HIGH) {
    if (protocol->last_short == false) {
      protocol->last_short = true;
    } else {
      pushed = true;
      rfid_bits_push_bit(protocol->encoded_data, JABLOTRON_ENCODED_BYTE_FULL_SIZE, false);
      protocol->last_short = false;
    }
  } else if (duration >= JABLOTRON_LONG_TIME_LOW && duration <= JABLOTRON_LONG_TIME_HIGH) {
    if (protocol->last_short == false) {
      pushed = true;
      rfid_bits_push_bit(protocol->encoded_data, JABLOTRON_ENCODED_BYTE_FULL_SIZE, true);
    } else {
      protocol->last_short = false;
    }
  } else {
    protocol->last_short = false;
  }

  if (pushed && can_be_decoded(protocol)) {
    decode(protocol);
    return true;
  }

  return false;
}

static bool encoder_start(rfid_jablotron_state_t *protocol) {
  rfid_bits_set_bits(protocol->encoded_data, 0, 0b11111111, 8);
  rfid_bits_set_bits(protocol->encoded_data, 8, 0b11111111, 8);

  rfid_bits_copy(protocol->encoded_data, 16, protocol->data, (rfid_bits_span_t){0, 40});

  rfid_bits_set_bits(protocol->encoded_data, 56, compute_checksum(protocol->encoded_data), 8);

  protocol->encoded_index = 0;
  protocol->last_short = false;
  protocol->last_level = false;
  return true;
}

static rfid_symbol_t encoder_yield(rfid_jablotron_state_t *protocol) {
  uint32_t duration;
  protocol->last_level = !protocol->last_level;

  bool bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_index);

  if (bit) {
    duration = JABLOTRON_LONG_TIME / 8;
    rfid_bits_increment_index(protocol->encoded_index, JABLOTRON_ENCODED_BIT_SIZE);
  } else {
    duration = JABLOTRON_SHORT_TIME / 8;
    if (protocol->last_short) {
      rfid_bits_increment_index(protocol->encoded_index, JABLOTRON_ENCODED_BIT_SIZE);
      protocol->last_short = false;
    } else {
      protocol->last_short = true;
    }
  }

  return rfid_symbol_make(protocol->last_level, duration);
}

static bool write_data(rfid_jablotron_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_DIPHASE | RFID_T5577_BITRATE_RF_64 | (2 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.count = 3;
    result = true;
  } else if (request->target == RFID_PROGRAM_EM4305) {
    request->em4305.word[4] = (RFID_EM4305_MODULATION_BIPHASE | RFID_EM4305_SET_BITRATE(64) |
                               (6 << RFID_EM4305_MAXBLOCK_SHIFT));
    uint32_t encoded_data_reversed[2] = {0};
    for (uint8_t i = 0; i < 64; i++) {
      encoded_data_reversed[i / 32] = (encoded_data_reversed[i / 32] << 1) |
                                      (rfid_bits_get_bit(protocol->encoded_data, (63 - i)) & 1);
    }
    request->em4305.word[5] = encoded_data_reversed[1];
    request->em4305.word[6] = encoded_data_reversed[0];
    request->em4305.mask = 0x70;
    result = true;
  }
  return result;
}

static void initialize_jablotron(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_jablotron(void *state) {
  decoder_start((rfid_jablotron_state_t *)state);
}
static bool feed_jablotron(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_jablotron_state_t *)state, level, duration);
}
static uint8_t *data_jablotron(void *state) {
  return get_data((rfid_jablotron_state_t *)state);
}
static bool encode_jablotron(void *state) {
  return encoder_start((rfid_jablotron_state_t *)state);
}
static rfid_symbol_t next_jablotron(void *state) {
  return encoder_yield((rfid_jablotron_state_t *)state);
}
static bool program_jablotron(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_jablotron_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_jablotron = {
    .info = {.name = "Jablotron",
             .data_size = JABLOTRON_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_jablotron_state_t),
    .initialize = initialize_jablotron,
    .reset = reset_jablotron,
    .feed = feed_jablotron,
    .data = data_jablotron,
    .encode = encode_jablotron,
    .next = next_jablotron,
    .program = program_jablotron,
};
