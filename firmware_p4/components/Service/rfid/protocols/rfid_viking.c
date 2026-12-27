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

static const char *TAG = "RFID_VIKING";

#define VIKING_CLOCK_PER_BIT (32)

#define VIKING_ENCODED_BIT_SIZE       (64)
#define VIKING_ENCODED_BYTE_SIZE      (((VIKING_ENCODED_BIT_SIZE) / 8))
#define VIKING_PREAMBLE_BIT_SIZE      (24)
#define VIKING_PREAMBLE_BYTE_SIZE     (3)
#define VIKING_ENCODED_BYTE_FULL_SIZE (VIKING_ENCODED_BYTE_SIZE + VIKING_PREAMBLE_BYTE_SIZE)
#define VIKING_DECODED_DATA_SIZE      4

#define VIKING_READ_SHORT_TIME  (128)
#define VIKING_READ_LONG_TIME   (256)
#define VIKING_READ_JITTER_TIME (60)

#define VIKING_READ_SHORT_TIME_LOW  (VIKING_READ_SHORT_TIME - VIKING_READ_JITTER_TIME)
#define VIKING_READ_SHORT_TIME_HIGH (VIKING_READ_SHORT_TIME + VIKING_READ_JITTER_TIME)
#define VIKING_READ_LONG_TIME_LOW   (VIKING_READ_LONG_TIME - VIKING_READ_JITTER_TIME)
#define VIKING_READ_LONG_TIME_HIGH  (VIKING_READ_LONG_TIME + VIKING_READ_JITTER_TIME)

typedef struct {
  uint8_t data[VIKING_DECODED_DATA_SIZE];
  uint8_t encoded_data[VIKING_ENCODED_BYTE_FULL_SIZE];

  uint8_t encoded_data_index;
  bool encoded_polarity;

  rfid_manchester_state_t decoder_manchester_state;
} rfid_viking_state_t;

static uint8_t *get_data(rfid_viking_state_t *protocol);
static void decode(rfid_viking_state_t *protocol);
static bool can_be_decoded(rfid_viking_state_t *protocol);
static void decoder_start(rfid_viking_state_t *protocol);
static bool decoder_feed(rfid_viking_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_viking_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_viking_state_t *protocol);
static bool write_data(rfid_viking_state_t *protocol, void *data);
static void initialize_viking(void *context);

static uint8_t *get_data(rfid_viking_state_t *protocol) {
  return protocol->data;
}

static void decode(rfid_viking_state_t *protocol) {
  rfid_bits_copy(protocol->data, 0, protocol->encoded_data, (rfid_bits_span_t){24, 32});
}

static bool can_be_decoded(rfid_viking_state_t *protocol) {
  if (rfid_bits_get_bits_16(protocol->encoded_data, 0, 16) != 0b1111001000000000)
    return false;
  if (rfid_bits_get_bits(protocol->encoded_data, 16, 8) != 0b00000000)
    return false;

  if (rfid_bits_get_bits_16(protocol->encoded_data, 64, 16) != 0b1111001000000000)
    return false;
  if (rfid_bits_get_bits(protocol->encoded_data, 80, 8) != 0b00000000)
    return false;

  uint32_t checksum = rfid_bits_get_bits(protocol->encoded_data, 0, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 8, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 16, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 24, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 32, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 40, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 48, 8) ^
                      rfid_bits_get_bits(protocol->encoded_data, 56, 8) ^ 0xA8;
  if (checksum != 0)
    return false;

  return true;
}

static void decoder_start(rfid_viking_state_t *protocol) {
  memset(protocol->encoded_data, 0, VIKING_ENCODED_BYTE_FULL_SIZE);
  rfid_manchester_advance(protocol->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &protocol->decoder_manchester_state,
                          NULL);
}

static bool decoder_feed(rfid_viking_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;

  if (duration > VIKING_READ_SHORT_TIME_LOW && duration < VIKING_READ_SHORT_TIME_HIGH) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (duration > VIKING_READ_LONG_TIME_LOW && duration < VIKING_READ_LONG_TIME_HIGH) {
    if (!level) {
      event = RFID_MANCHESTER_LONG_HIGH;
    } else {
      event = RFID_MANCHESTER_LONG_LOW;
    }
  }

  if (event != RFID_MANCHESTER_RESET) {
    bool data;
    bool data_ok = rfid_manchester_advance(
        protocol->decoder_manchester_state, event, &protocol->decoder_manchester_state, &data);

    if (data_ok) {
      rfid_bits_push_bit(protocol->encoded_data, VIKING_ENCODED_BYTE_FULL_SIZE, data);

      if (can_be_decoded(protocol)) {
        decode(protocol);
        result = true;
      }
    }
  }

  return result;
}

static bool encoder_start(rfid_viking_state_t *protocol) {
  rfid_bits_set_bits(protocol->encoded_data, 0, 0b11110010, 8);
  rfid_bits_set_bits(protocol->encoded_data, 8, 0b00000000, 8);
  rfid_bits_set_bits(protocol->encoded_data, 16, 0b00000000, 8);

  rfid_bits_copy(protocol->encoded_data, 24, protocol->data, (rfid_bits_span_t){0, 32});

  uint32_t id = rfid_bits_get_bits_32(protocol->data, 0, 32);
  uint8_t checksum =
      ((id >> 24) & 0xFF) ^ ((id >> 16) & 0xFF) ^ ((id >> 8) & 0xFF) ^ (id & 0xFF) ^ 0xF2 ^ 0xA8;
  rfid_bits_set_bits(protocol->encoded_data, 56, checksum, 8);

  return true;
}

static rfid_symbol_t encoder_yield(rfid_viking_state_t *protocol) {
  bool level = rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_data_index);
  uint32_t duration = VIKING_CLOCK_PER_BIT / 2;

  if (protocol->encoded_polarity) {
    protocol->encoded_polarity = false;
  } else {
    level = !level;

    protocol->encoded_polarity = true;
    rfid_bits_increment_index(protocol->encoded_data_index, VIKING_ENCODED_BIT_SIZE);
  }

  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_viking_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_32 |
                               (2 << RFID_T5577_MAXBLOCK_SHIFT));
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.count = 3;
    result = true;
  } else if (request->target == RFID_PROGRAM_EM4305) {
    request->em4305.word[4] = (RFID_EM4305_MODULATION_MANCHESTER | RFID_EM4305_SET_BITRATE(32) |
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

static void initialize_viking(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_viking(void *state) {
  decoder_start((rfid_viking_state_t *)state);
}
static bool feed_viking(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_viking_state_t *)state, level, duration);
}
static uint8_t *data_viking(void *state) {
  return get_data((rfid_viking_state_t *)state);
}
static bool encode_viking(void *state) {
  return encoder_start((rfid_viking_state_t *)state);
}
static rfid_symbol_t next_viking(void *state) {
  return encoder_yield((rfid_viking_state_t *)state);
}
static bool program_viking(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_viking_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_viking = {
    .info = {.name = "Viking",
             .data_size = VIKING_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_viking_state_t),
    .initialize = initialize_viking,
    .reset = reset_viking,
    .feed = feed_viking,
    .data = data_viking,
    .encode = encode_viking,
    .next = next_viking,
    .program = program_viking,
};
