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

static const char *TAG = "RFID_IO_PROX_XSF";

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define IOPROXXSF_DECODED_DATA_SIZE (4)
#define IOPROXXSF_ENCODED_DATA_SIZE (8)

#define IOPROXXSF_BIT_SIZE     (8)
#define IOPROXXSF_BIT_MAX_SIZE (IOPROXXSF_BIT_SIZE * IOPROXXSF_ENCODED_DATA_SIZE)

typedef struct {
  rfid_fsk_demod_t fsk_demod;
} rfid_ioprox_xsfdecoder_state_t;

typedef struct {
  rfid_fsk_osc_t fsk_osc;
  uint8_t encoded_index;
} rfid_ioprox_xsfencoder_state_t;

typedef struct {
  rfid_ioprox_xsfencoder_state_t encoder;
  rfid_ioprox_xsfdecoder_state_t decoder;
  uint8_t encoded_data[IOPROXXSF_ENCODED_DATA_SIZE];
  uint8_t data[IOPROXXSF_DECODED_DATA_SIZE];
} rfid_ioprox_xsf_state_t;

static uint8_t *get_data(rfid_ioprox_xsf_state_t *protocol);
static void decoder_start(rfid_ioprox_xsf_state_t *protocol);
static uint8_t compute_checksum(const uint8_t *data);
static bool can_be_decoded(const uint8_t *encoded_data);
static void decode(const uint8_t *encoded_data, uint8_t *decoded_data);
static bool decoder_feed(rfid_ioprox_xsf_state_t *protocol, bool level, uint32_t duration);
static void encode(const uint8_t *decoded_data, uint8_t *encoded_data);
static bool encoder_start(rfid_ioprox_xsf_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_ioprox_xsf_state_t *protocol);
static bool write_data(rfid_ioprox_xsf_state_t *protocol, void *data);
static void initialize_io_prox_xsf(void *context);

static uint8_t *get_data(rfid_ioprox_xsf_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_ioprox_xsf_state_t *protocol) {
  memset(protocol->encoded_data, 0, IOPROXXSF_ENCODED_DATA_SIZE);
}

static uint8_t compute_checksum(const uint8_t *data) {
  uint8_t checksum = 0;

  for (size_t i = 1; i <= 5; i++) {
    checksum += rfid_bits_get_bits(data, 9 * i, 8);
  }

  return 0xFF - checksum;
}

static bool can_be_decoded(const uint8_t *encoded_data) {
  if (encoded_data[0] != 0b00000000) {
    return false;
  }
  if ((encoded_data[1] >> 6) != 0b01) {
    return false;
  }

  if (rfid_bits_bit_is_not_set(encoded_data[2], 6)) {
    return false;
  }
  if (rfid_bits_bit_is_not_set(encoded_data[3], 5)) {
    return false;
  }
  if (rfid_bits_bit_is_not_set(encoded_data[4], 4)) {
    return false;
  }
  if (rfid_bits_bit_is_not_set(encoded_data[5], 3)) {
    return false;
  }
  if (rfid_bits_bit_is_not_set(encoded_data[6], 2)) {
    return false;
  }
  if (rfid_bits_bit_is_not_set(encoded_data[7], 1)) {
    return false;
  }
  if (rfid_bits_bit_is_not_set(encoded_data[7], 0)) {
    return false;
  }

  uint8_t checksum = compute_checksum(encoded_data);
  uint8_t checkval = rfid_bits_get_bits(encoded_data, 54, 8);

  if (checksum != checkval) {
    return false;
  }

  return true;
}

static void decode(const uint8_t *encoded_data, uint8_t *decoded_data) {
  decoded_data[0] = rfid_bits_get_bits(encoded_data, 18, 8);

  decoded_data[1] = rfid_bits_get_bits(encoded_data, 27, 8);

  decoded_data[2] = rfid_bits_get_bits(encoded_data, 36, 8);
  decoded_data[3] = rfid_bits_get_bits(encoded_data, 45, 8);
}

static bool decoder_feed(rfid_ioprox_xsf_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  uint32_t count;
  bool value;

  rfid_fsk_result_t modem_result;
  rfid_fsk_feed(&protocol->decoder.fsk_demod, level, duration, &modem_result);
  *(&value) = modem_result.value;
  *(&count) = modem_result.count;
  for (size_t i = 0; i < count; i++) {
    rfid_bits_push_bit(protocol->encoded_data, IOPROXXSF_ENCODED_DATA_SIZE, value);
    if (can_be_decoded(protocol->encoded_data)) {
      decode(protocol->encoded_data, protocol->data);
      result = true;
      break;
    }
  }

  return result;
}

static void encode(const uint8_t *decoded_data, uint8_t *encoded_data) {
  rfid_bits_set_bits(encoded_data, 0, 0b00000000, 8);
  rfid_bits_set_bit(encoded_data, 8, 0);

  rfid_bits_set_bits(encoded_data, 9, 0b11110000, 8);
  rfid_bits_set_bit(encoded_data, 17, 1);

  rfid_bits_set_bits(encoded_data, 18, decoded_data[0], 8);
  rfid_bits_set_bit(encoded_data, 26, 1);

  rfid_bits_set_bits(encoded_data, 27, decoded_data[1], 8);
  rfid_bits_set_bit(encoded_data, 35, 1);

  rfid_bits_set_bits(encoded_data, 36, decoded_data[2], 8);
  rfid_bits_set_bit(encoded_data, 44, 1);

  rfid_bits_set_bits(encoded_data, 45, decoded_data[3], 8);
  rfid_bits_set_bit(encoded_data, 53, 1);

  rfid_bits_set_bits(encoded_data, 54, compute_checksum(encoded_data), 8);
  rfid_bits_set_bit(encoded_data, 62, 1);
  rfid_bits_set_bit(encoded_data, 63, 1);
}

static bool encoder_start(rfid_ioprox_xsf_state_t *protocol) {
  encode(protocol->data, protocol->encoded_data);
  protocol->encoder.encoded_index = 0;
  rfid_fsk_osc_reset(&protocol->encoder.fsk_osc);
  return true;
}

static rfid_symbol_t encoder_yield(rfid_ioprox_xsf_state_t *protocol) {
  bool level;
  uint32_t duration;

  bool bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoder.encoded_index);
  bool advance = rfid_fsk_osc_next_half(&protocol->encoder.fsk_osc, bit, &level, &duration);

  if (advance) {
    rfid_bits_increment_index(protocol->encoder.encoded_index, IOPROXXSF_BIT_MAX_SIZE);
  }
  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_ioprox_xsf_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encode(protocol->data, protocol->encoded_data);
  decode(protocol->encoded_data, protocol->data);

  encode(protocol->data, protocol->encoded_data);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_FSK2a | RFID_T5577_BITRATE_RF_64 | (2 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.count = 3;
    result = true;
  }
  return result;
}

static void initialize_io_prox_xsf(void *context) {
  rfid_ioprox_xsf_state_t *protocol = context;
  rfid_fsk_initialize(&protocol->decoder.fsk_demod, (rfid_fsk_config_t){MIN_TIME, 8, MAX_TIME, 6});
  rfid_fsk_osc_initialize(&protocol->encoder.fsk_osc, 8, 10, 64);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_io_prox_xsf(void *state) {
  decoder_start((rfid_ioprox_xsf_state_t *)state);
}
static bool feed_io_prox_xsf(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_ioprox_xsf_state_t *)state, level, duration);
}
static uint8_t *data_io_prox_xsf(void *state) {
  return get_data((rfid_ioprox_xsf_state_t *)state);
}
static bool encode_io_prox_xsf(void *state) {
  return encoder_start((rfid_ioprox_xsf_state_t *)state);
}
static rfid_symbol_t next_io_prox_xsf(void *state) {
  return encoder_yield((rfid_ioprox_xsf_state_t *)state);
}
static bool program_io_prox_xsf(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_ioprox_xsf_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_io_prox_xsf = {
    .info = {.name = "IoProxXSF",
             .data_size = IOPROXXSF_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_ioprox_xsf_state_t),
    .initialize = initialize_io_prox_xsf,
    .reset = reset_io_prox_xsf,
    .feed = feed_io_prox_xsf,
    .data = data_io_prox_xsf,
    .encode = encode_io_prox_xsf,
    .next = next_io_prox_xsf,
    .program = program_io_prox_xsf,
};
