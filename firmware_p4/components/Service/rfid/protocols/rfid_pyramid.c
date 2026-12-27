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

static const char *TAG = "RFID_PYRAMID";

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define PYRAMID_DATA_SIZE     13
#define PYRAMID_PREAMBLE_SIZE 3

#define PYRAMID_ENCODED_DATA_SIZE \
  (PYRAMID_PREAMBLE_SIZE + PYRAMID_DATA_SIZE + PYRAMID_PREAMBLE_SIZE)
#define PYRAMID_ENCODED_BIT_SIZE  ((PYRAMID_PREAMBLE_SIZE + PYRAMID_DATA_SIZE) * 8)
#define PYRAMID_DECODED_DATA_SIZE (4)
#define PYRAMID_DECODED_BIT_SIZE  ((PYRAMID_ENCODED_BIT_SIZE - PYRAMID_PREAMBLE_SIZE * 8) / 2)

typedef struct {
  rfid_fsk_demod_t fsk_demod;
} rfid_pyramid_decoder_state_t;

typedef struct {
  rfid_fsk_osc_t fsk_osc;
  uint8_t encoded_index;
  uint32_t pulse;
} rfid_pyramid_encoder_state_t;

typedef struct {
  rfid_pyramid_decoder_state_t decoder;
  rfid_pyramid_encoder_state_t encoder;
  uint8_t encoded_data[PYRAMID_ENCODED_DATA_SIZE];
  uint8_t data[PYRAMID_DECODED_DATA_SIZE];
} rfid_pyramid_state_t;

static uint8_t *get_data(rfid_pyramid_state_t *protocol);
static void decoder_start(rfid_pyramid_state_t *protocol);
static bool can_be_decoded(uint8_t *data);
static void decode(rfid_pyramid_state_t *protocol);
static bool decoder_feed(rfid_pyramid_state_t *protocol, bool level, uint32_t duration);
static bool get_parity(const uint8_t *bits, uint8_t type, int length);
static void
add_wiegand_parity(uint8_t *target, uint8_t target_position, uint8_t *source, uint8_t length);
static void encode(rfid_pyramid_state_t *protocol);
static bool encoder_start(rfid_pyramid_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_pyramid_state_t *protocol);
static bool write_data(rfid_pyramid_state_t *protocol, void *data);
static void initialize_pyramid(void *context);

static uint8_t *get_data(rfid_pyramid_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_pyramid_state_t *protocol) {
  memset(protocol->encoded_data, 0, PYRAMID_ENCODED_DATA_SIZE);
}

static bool can_be_decoded(uint8_t *data) {
  if (rfid_bits_get_bits_16(data, 0, 16) != 0b0000000000000001 ||
      rfid_bits_get_bits(data, 16, 8) != 0b00000001) {
    return false;
  }

  if (rfid_bits_get_bits_16(data, 128, 16) != 0b0000000000000001 ||
      rfid_bits_get_bits(data, 136, 8) != 0b00000001) {
    return false;
  }

  uint8_t checksum = rfid_bits_get_bits(data, 120, 8);
  uint8_t checksum_data[13] = {0x00};
  for (uint8_t i = 0; i < 13; i++) {
    checksum_data[i] = rfid_bits_get_bits(data, 16 + (i * 8), 8);
  }

  uint8_t calc_checksum = rfid_bits_crc8(checksum_data,
                                         13,
                                         (rfid_bits_crc_config_t){.polynomial = 0x31,
                                                                  .initial = 0x00,
                                                                  .reflect_input = true,
                                                                  .reflect_output = true,
                                                                  .xor_out = 0x00});
  if (checksum != calc_checksum)
    return false;

  rfid_bits_remove_bit_every_nth(data, 8, 15 * 8, 8);

  int j;
  for (j = 0; j < 105; ++j) {
    if (rfid_bits_get_bit(data, j))
      break;
  }
  uint8_t fmt_len = 105 - j;

  if (fmt_len != RFID_PYRAMID_FORMAT_BITS)
    return false;

  return true;
}

static void decode(rfid_pyramid_state_t *protocol) {
  rfid_bits_set_bits(protocol->data, 0, RFID_PYRAMID_FORMAT_BITS, 8);

  rfid_bits_copy(protocol->data, 8, protocol->encoded_data, (rfid_bits_span_t){73 + 8, 8});

  rfid_bits_copy(protocol->data, 16, protocol->encoded_data, (rfid_bits_span_t){81 + 8, 16});
}

static bool decoder_feed(rfid_pyramid_state_t *protocol, bool level, uint32_t duration) {
  bool value;
  uint32_t count;
  bool result = false;

  rfid_fsk_result_t modem_result;
  rfid_fsk_feed(&protocol->decoder.fsk_demod, level, duration, &modem_result);
  *(&value) = modem_result.value;
  *(&count) = modem_result.count;
  if (count > 0) {
    for (size_t i = 0; i < count; i++) {
      rfid_bits_push_bit(protocol->encoded_data, PYRAMID_ENCODED_DATA_SIZE, value);
      if (can_be_decoded(protocol->encoded_data)) {
        decode(protocol);
        result = true;
      }
    }
  }

  return result;
}

static bool get_parity(const uint8_t *bits, uint8_t type, int length) {
  int x;
  for (x = 0; length > 0; --length)
    x += rfid_bits_get_bit(bits, length - 1);
  x %= 2;
  return x ^ type;
}

static void
add_wiegand_parity(uint8_t *target, uint8_t target_position, uint8_t *source, uint8_t length) {
  rfid_bits_set_bit(target, target_position, get_parity(source, 0, length / 2));
  rfid_bits_copy(target, target_position + 1, source, (rfid_bits_span_t){0, length});
  bool odd = true;
  for (uint8_t i = length / 2; i < length; i++)
    odd ^= rfid_bits_get_bit(source, i);
  rfid_bits_set_bit(target, target_position + length + 1, odd);
}

static void encode(rfid_pyramid_state_t *protocol) {
  memset(protocol->encoded_data, 0, sizeof(protocol->encoded_data));

  uint8_t pre[16];
  memset(pre, 0, sizeof(pre));

  rfid_bits_set_bit(pre, 79, 1);

  uint8_t wiegand[3];
  memset(wiegand, 0, sizeof(wiegand));

  rfid_bits_copy(wiegand, 0, protocol->data, (rfid_bits_span_t){8, 8});

  rfid_bits_copy(wiegand, 8, protocol->data, (rfid_bits_span_t){16, 16});

  add_wiegand_parity(pre, 80, wiegand, 24);

  rfid_bits_add_parity(pre, protocol->encoded_data, (rfid_bits_parity_layout_t){8, 8, 102, 8, 1});

  uint8_t checksum_buffer[13];
  for (uint8_t i = 0; i < 13; i++)
    checksum_buffer[i] = rfid_bits_get_bits(protocol->encoded_data, 16 + (i * 8), 8);

  uint8_t crc = rfid_bits_crc8(checksum_buffer,
                               13,
                               (rfid_bits_crc_config_t){.polynomial = 0x31,
                                                        .initial = 0x00,
                                                        .reflect_input = true,
                                                        .reflect_output = true,
                                                        .xor_out = 0x00});
  rfid_bits_set_bits(protocol->encoded_data, 120, crc, 8);
}

static bool encoder_start(rfid_pyramid_state_t *protocol) {
  protocol->encoder.encoded_index = 0;
  protocol->encoder.pulse = 0;
  encode(protocol);

  return true;
}

static rfid_symbol_t encoder_yield(rfid_pyramid_state_t *protocol) {
  bool level = 0;
  uint32_t duration = 0;

  if (protocol->encoder.pulse == 0) {
    uint8_t bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoder.encoded_index);

    bool advance = rfid_fsk_osc_next(&protocol->encoder.fsk_osc, bit, &duration);

    if (advance) {
      rfid_bits_increment_index(protocol->encoder.encoded_index, PYRAMID_ENCODED_BIT_SIZE);
    }

    duration = duration / 2;
    protocol->encoder.pulse = duration;
    level = true;
  } else {
    duration = protocol->encoder.pulse;
    protocol->encoder.pulse = 0;
    level = false;
  }

  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_pyramid_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encode(protocol);
  rfid_bits_remove_bit_every_nth(protocol->encoded_data, 8, 15 * 8, 8);
  decode(protocol);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_FSK2a | RFID_T5577_BITRATE_RF_50 | (4 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.block[4] = rfid_bits_get_bits_32(protocol->encoded_data, 96, 32);
    request->t5577.count = 5;
    result = true;
  }
  return result;
}

static void initialize_pyramid(void *context) {
  rfid_pyramid_state_t *protocol = context;
  rfid_fsk_initialize(&protocol->decoder.fsk_demod, (rfid_fsk_config_t){MIN_TIME, 6, MAX_TIME, 5});
  rfid_fsk_osc_initialize(&protocol->encoder.fsk_osc, 8, 10, 50);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_pyramid(void *state) {
  decoder_start((rfid_pyramid_state_t *)state);
}
static bool feed_pyramid(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_pyramid_state_t *)state, level, duration);
}
static uint8_t *data_pyramid(void *state) {
  return get_data((rfid_pyramid_state_t *)state);
}
static bool encode_pyramid(void *state) {
  return encoder_start((rfid_pyramid_state_t *)state);
}
static rfid_symbol_t next_pyramid(void *state) {
  return encoder_yield((rfid_pyramid_state_t *)state);
}
static bool program_pyramid(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_pyramid_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_pyramid = {
    .info = {.name = "Pyramid",
             .data_size = PYRAMID_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_pyramid_state_t),
    .initialize = initialize_pyramid,
    .reset = reset_pyramid,
    .feed = feed_pyramid,
    .data = data_pyramid,
    .encode = encode_pyramid,
    .next = next_pyramid,
    .program = program_pyramid,
};
