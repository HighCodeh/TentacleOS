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

static const char *TAG = "RFID_AWID";

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define AWID_DECODED_DATA_SIZE (9)
#define AWID_DEFAULT_WIDTH     26U

#define AWID_ENCODED_BIT_SIZE  (96)
#define AWID_ENCODED_DATA_SIZE (((AWID_ENCODED_BIT_SIZE) / 8) + 1)
#define AWID_ENCODED_DATA_LAST (AWID_ENCODED_DATA_SIZE - 1)

typedef struct {
  rfid_fsk_demod_t fsk_demod;
} rfid_awid_decoder_state_t;

typedef struct {
  rfid_fsk_osc_t fsk_osc;
  uint8_t encoded_index;
} rfid_awid_encoder_state_t;

typedef struct {
  rfid_awid_decoder_state_t decoder;
  rfid_awid_encoder_state_t encoder;
  uint8_t encoded_data[AWID_ENCODED_DATA_SIZE];
  uint8_t data[AWID_DECODED_DATA_SIZE];
} rfid_awid_state_t;

static uint8_t *get_data(rfid_awid_state_t *protocol);
static void decoder_start(rfid_awid_state_t *protocol);
static bool can_be_decoded(uint8_t *data);
static void decode(uint8_t *encoded_data, uint8_t *decoded_data);
static bool decoder_feed(rfid_awid_state_t *protocol, bool level, uint32_t duration);
static void encode(const uint8_t *decoded_data, uint8_t *encoded_data);
static bool encoder_start(rfid_awid_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_awid_state_t *protocol);
static bool write_data(rfid_awid_state_t *protocol, void *data);
static void initialize_awid(void *context);

bool rfid_awid_has_format(uint8_t width) {
  static const uint8_t widths[] = {AWID_DEFAULT_WIDTH, 34, 36, 37, 50};
  for (size_t i = 0; i < RFID_COUNT_OF(widths); i++) {
    if (width == widths[i])
      return true;
  }
  return false;
}

static uint8_t *get_data(rfid_awid_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_awid_state_t *protocol) {
  memset(protocol->encoded_data, 0, AWID_ENCODED_DATA_SIZE);
}

static bool can_be_decoded(uint8_t *data) {
  bool result = false;

  do {
    if (data[0] != 0b00000001 || data[AWID_ENCODED_DATA_LAST] != 0b00000001)
      break;

    bool parity_error = rfid_bits_test_parity(data, (rfid_bits_span_t){8, 88}, RFID_PARITY_ODD, 4);
    if (parity_error)
      break;

    rfid_bits_remove_bit_every_nth(data, 8, 88, 4);

    uint8_t len = rfid_bits_get_bits(data, 8, 8);
    if (!rfid_awid_has_format(len))
      break;

    result = true;
  } while (false);

  return result;
}

static void decode(uint8_t *encoded_data, uint8_t *decoded_data) {
  rfid_bits_copy(decoded_data, 0, encoded_data, (rfid_bits_span_t){8, 66});
}

static bool decoder_feed(rfid_awid_state_t *protocol, bool level, uint32_t duration) {
  bool value;
  uint32_t count;
  bool result = false;

  rfid_fsk_result_t modem_result;
  rfid_fsk_feed(&protocol->decoder.fsk_demod, level, duration, &modem_result);
  *(&value) = modem_result.value;
  *(&count) = modem_result.count;
  if (count > 0) {
    for (size_t i = 0; i < count; i++) {
      rfid_bits_push_bit(protocol->encoded_data, AWID_ENCODED_DATA_SIZE, value);
      if (can_be_decoded(protocol->encoded_data)) {
        decode(protocol->encoded_data, protocol->data);

        result = true;
        break;
      }
    }
  }

  return result;
}

static void encode(const uint8_t *decoded_data, uint8_t *encoded_data) {
  memset(encoded_data, 0, AWID_ENCODED_DATA_SIZE);

  rfid_bits_set_bits(encoded_data, 0, 0b00000001, 8);

  for (size_t i = 0; i < 88 / 4; i++) {
    uint8_t value = rfid_bits_get_bits(decoded_data, i * 3, 3) << 1;
    value |= rfid_bits_test_parity_32(value, RFID_PARITY_ODD);
    rfid_bits_set_bits(encoded_data, 8 + i * 4, value, 4);
  }
}

static bool encoder_start(rfid_awid_state_t *protocol) {
  encode(protocol->data, (uint8_t *)protocol->encoded_data);
  protocol->encoder.encoded_index = 0;
  rfid_fsk_osc_reset(&protocol->encoder.fsk_osc);
  return true;
}

static rfid_symbol_t encoder_yield(rfid_awid_state_t *protocol) {
  bool level;
  uint32_t duration;

  bool bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoder.encoded_index);
  bool advance = rfid_fsk_osc_next_half(&protocol->encoder.fsk_osc, bit, &level, &duration);

  if (advance) {
    rfid_bits_increment_index(protocol->encoder.encoded_index, AWID_ENCODED_BIT_SIZE);
  }
  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_awid_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  if (!rfid_awid_has_format(protocol->data[0]))
    protocol->data[0] = AWID_DEFAULT_WIDTH;

  encode(protocol->data, (uint8_t *)protocol->encoded_data);
  rfid_bits_remove_bit_every_nth((uint8_t *)protocol->encoded_data, 8, 88, 4);
  decode(protocol->encoded_data, protocol->data);

  encode(protocol->data, (uint8_t *)protocol->encoded_data);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_FSK2a | RFID_T5577_BITRATE_RF_50 | (3 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.count = 4;
    result = true;
  }
  return result;
}

static void initialize_awid(void *context) {
  rfid_awid_state_t *protocol = context;
  rfid_fsk_initialize(&protocol->decoder.fsk_demod, (rfid_fsk_config_t){MIN_TIME, 6, MAX_TIME, 5});
  rfid_fsk_osc_initialize(&protocol->encoder.fsk_osc, 8, 10, 50);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_awid(void *state) {
  decoder_start((rfid_awid_state_t *)state);
}
static bool feed_awid(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_awid_state_t *)state, level, duration);
}
static uint8_t *data_awid(void *state) {
  return get_data((rfid_awid_state_t *)state);
}
static bool encode_awid(void *state) {
  return encoder_start((rfid_awid_state_t *)state);
}
static rfid_symbol_t next_awid(void *state) {
  return encoder_yield((rfid_awid_state_t *)state);
}
static bool program_awid(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_awid_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_awid = {
    .info = {.name = "AWID",
             .data_size = AWID_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_awid_state_t),
    .initialize = initialize_awid,
    .reset = reset_awid,
    .feed = feed_awid,
    .data = data_awid,
    .encode = encode_awid,
    .next = next_awid,
    .program = program_awid,
};
