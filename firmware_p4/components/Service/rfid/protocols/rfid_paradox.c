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

static const char *TAG = "RFID_PARADOX";

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define PARADOX_DECODED_DATA_SIZE (6)

#define PARADOX_PREAMBLE_LENGTH   (8)
#define PARADOX_ENCODED_BIT_SIZE  (96)
#define PARADOX_ENCODED_DATA_SIZE (((PARADOX_ENCODED_BIT_SIZE) / 8) + 1)
#define PARADOX_ENCODED_DATA_LAST (PARADOX_ENCODED_DATA_SIZE - 1)

typedef struct {
  rfid_fsk_demod_t fsk_demod;
} rfid_paradox_decoder_state_t;

typedef struct {
  rfid_fsk_osc_t fsk_osc;
  uint8_t encoded_index;
} rfid_paradox_encoder_state_t;

typedef struct {
  rfid_paradox_decoder_state_t decoder;
  rfid_paradox_encoder_state_t encoder;
  uint8_t encoded_data[PARADOX_ENCODED_DATA_SIZE];
  uint8_t data[PARADOX_DECODED_DATA_SIZE];
} rfid_paradox_state_t;

static uint8_t *get_data(rfid_paradox_state_t *protocol);
static void decoder_start(rfid_paradox_state_t *protocol);
static bool can_be_decoded(rfid_paradox_state_t *protocol);
static void decode(uint8_t *encoded_data, uint8_t *decoded_data);
static bool decoder_feed(rfid_paradox_state_t *protocol, bool level, uint32_t duration);
static void encode(const uint8_t *decoded_data, uint8_t *encoded_data);
static bool encoder_start(rfid_paradox_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_paradox_state_t *protocol);
static bool write_data(rfid_paradox_state_t *protocol, void *data);
static void initialize_paradox(void *context);

static uint8_t *get_data(rfid_paradox_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_paradox_state_t *protocol) {
  memset(protocol->encoded_data, 0, PARADOX_ENCODED_DATA_SIZE);
}

static bool can_be_decoded(rfid_paradox_state_t *protocol) {
  if (protocol->encoded_data[0] != 0b00001111 ||
      protocol->encoded_data[PARADOX_ENCODED_DATA_LAST] != 0b00001111)
    return false;

  for (uint32_t i = PARADOX_PREAMBLE_LENGTH; i < 96; i += 2) {
    if (rfid_bits_get_bit(protocol->encoded_data, i) ==
        rfid_bits_get_bit(protocol->encoded_data, i + 1)) {
      return false;
    }
  }

  return true;
}

static void decode(uint8_t *encoded_data, uint8_t *decoded_data) {
  for (uint32_t i = PARADOX_PREAMBLE_LENGTH; i < 96; i += 2) {
    if (rfid_bits_get_bits(encoded_data, i, 2) == 0b01) {
      rfid_bits_push_bit(decoded_data, PARADOX_DECODED_DATA_SIZE, 0);
    } else if (rfid_bits_get_bits(encoded_data, i, 2) == 0b10) {
      rfid_bits_push_bit(decoded_data, PARADOX_DECODED_DATA_SIZE, 1);
    }
  }
  rfid_bits_push_bit(decoded_data, PARADOX_DECODED_DATA_SIZE, 0);
  rfid_bits_push_bit(decoded_data, PARADOX_DECODED_DATA_SIZE, 0);
  rfid_bits_push_bit(decoded_data, PARADOX_DECODED_DATA_SIZE, 0);
  rfid_bits_push_bit(decoded_data, PARADOX_DECODED_DATA_SIZE, 0);
}

static bool decoder_feed(rfid_paradox_state_t *protocol, bool level, uint32_t duration) {
  bool value;
  uint32_t count;

  rfid_fsk_result_t modem_result;
  rfid_fsk_feed(&protocol->decoder.fsk_demod, level, duration, &modem_result);
  *(&value) = modem_result.value;
  *(&count) = modem_result.count;
  if (count > 0) {
    for (size_t i = 0; i < count; i++) {
      rfid_bits_push_bit(protocol->encoded_data, PARADOX_ENCODED_DATA_SIZE, value);
      if (can_be_decoded(protocol)) {
        decode(protocol->encoded_data, protocol->data);

        return true;
      }
    }
  }

  return false;
}

static void encode(const uint8_t *decoded_data, uint8_t *encoded_data) {
  rfid_bits_set_bits(encoded_data, 0, 0b00001111, 8);

  for (size_t i = 0; i < 44; i++) {
    if (rfid_bits_get_bit(decoded_data, i)) {
      rfid_bits_set_bits(encoded_data, PARADOX_PREAMBLE_LENGTH + i * 2, 0b10, 2);
    } else {
      rfid_bits_set_bits(encoded_data, PARADOX_PREAMBLE_LENGTH + i * 2, 0b01, 2);
    }
  }
}

static bool encoder_start(rfid_paradox_state_t *protocol) {
  encode(protocol->data, (uint8_t *)protocol->encoded_data);
  protocol->encoder.encoded_index = 0;
  rfid_fsk_osc_reset(&protocol->encoder.fsk_osc);
  return true;
}

static rfid_symbol_t encoder_yield(rfid_paradox_state_t *protocol) {
  bool level;
  uint32_t duration;

  bool bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoder.encoded_index);
  bool advance = rfid_fsk_osc_next_half(&protocol->encoder.fsk_osc, bit, &level, &duration);

  if (advance) {
    rfid_bits_increment_index(protocol->encoder.encoded_index, PARADOX_ENCODED_BIT_SIZE);
  }
  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_paradox_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encode(protocol->data, (uint8_t *)protocol->encoded_data);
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

static void initialize_paradox(void *context) {
  rfid_paradox_state_t *protocol = context;
  rfid_fsk_initialize(&protocol->decoder.fsk_demod, (rfid_fsk_config_t){MIN_TIME, 6, MAX_TIME, 5});
  rfid_fsk_osc_initialize(&protocol->encoder.fsk_osc, 8, 10, 50);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_paradox(void *state) {
  decoder_start((rfid_paradox_state_t *)state);
}
static bool feed_paradox(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_paradox_state_t *)state, level, duration);
}
static uint8_t *data_paradox(void *state) {
  return get_data((rfid_paradox_state_t *)state);
}
static bool encode_paradox(void *state) {
  return encoder_start((rfid_paradox_state_t *)state);
}
static rfid_symbol_t next_paradox(void *state) {
  return encoder_yield((rfid_paradox_state_t *)state);
}
static bool program_paradox(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_paradox_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_paradox = {
    .info = {.name = "Paradox",
             .data_size = PARADOX_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_paradox_state_t),
    .initialize = initialize_paradox,
    .reset = reset_paradox,
    .feed = feed_paradox,
    .data = data_paradox,
    .encode = encode_paradox,
    .next = next_paradox,
    .program = program_paradox,
};
