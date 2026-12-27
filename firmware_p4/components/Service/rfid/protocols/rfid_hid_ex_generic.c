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

static const char *TAG = "RFID_HID_EX_GENERIC";

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define HID_DATA_SIZE     23
#define HID_PREAMBLE_SIZE 1

#define HID_ENCODED_DATA_SIZE (HID_PREAMBLE_SIZE + HID_DATA_SIZE + HID_PREAMBLE_SIZE)
#define HID_ENCODED_BIT_SIZE  ((HID_PREAMBLE_SIZE + HID_DATA_SIZE) * 8)
#define HID_DECODED_DATA_SIZE (12)
#define HID_DECODED_BIT_SIZE  ((HID_ENCODED_BIT_SIZE - HID_PREAMBLE_SIZE * 8) / 2)

#define HID_PREAMBLE 0x1D

typedef struct {
  rfid_fsk_demod_t fsk_demod;
} rfid_hidex_decoder_state_t;

typedef struct {
  rfid_fsk_osc_t fsk_osc;
  uint8_t encoded_index;
  uint32_t pulse;
} rfid_hidex_encoder_state_t;

typedef struct {
  rfid_hidex_decoder_state_t decoder;
  rfid_hidex_encoder_state_t encoder;
  uint8_t encoded_data[HID_ENCODED_DATA_SIZE];
  uint8_t data[HID_DECODED_DATA_SIZE];
  size_t protocol_size;
} rfid_hidex_state_t;

static uint8_t *get_data(rfid_hidex_state_t *protocol);
static void decoder_start(rfid_hidex_state_t *protocol);
static bool can_be_decoded(const uint8_t *data);
static void decode(const uint8_t *from, uint8_t *to);
static bool decoder_feed(rfid_hidex_state_t *protocol, bool level, uint32_t duration);
static void encode(rfid_hidex_state_t *protocol);
static bool encoder_start(rfid_hidex_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_hidex_state_t *protocol);
static bool write_data(rfid_hidex_state_t *protocol, void *data);
static void initialize_hid_ex_generic(void *context);

static uint8_t *get_data(rfid_hidex_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_hidex_state_t *protocol) {
  memset(protocol->encoded_data, 0, HID_ENCODED_DATA_SIZE);
}

static bool can_be_decoded(const uint8_t *data) {
  if (data[0] != HID_PREAMBLE || data[HID_PREAMBLE_SIZE + HID_DATA_SIZE] != HID_PREAMBLE) {
    return false;
  }

  for (size_t i = HID_PREAMBLE_SIZE; i < (HID_PREAMBLE_SIZE + HID_DATA_SIZE); i++) {
    for (size_t n = 0; n < 4; n++) {
      uint8_t bit_pair = (data[i] >> (n * 2)) & 0b11;
      if (bit_pair == 0b11 || bit_pair == 0b00) {
        return false;
      }
    }
  }

  return true;
}

static void decode(const uint8_t *from, uint8_t *to) {
  size_t bit_index = 0;
  for (size_t i = HID_PREAMBLE_SIZE; i < (HID_PREAMBLE_SIZE + HID_DATA_SIZE); i++) {
    for (size_t n = 0; n < 4; n++) {
      uint8_t bit_pair = (from[i] >> (6 - (n * 2))) & 0b11;
      if (bit_pair == 0b01) {
        rfid_bits_set_bit(to, bit_index, 0);
      } else if (bit_pair == 0b10) {
        rfid_bits_set_bit(to, bit_index, 1);
      }
      bit_index++;
    }
  }
}

static bool decoder_feed(rfid_hidex_state_t *protocol, bool level, uint32_t duration) {
  bool value;
  uint32_t count;
  bool result = false;

  rfid_fsk_result_t modem_result;
  rfid_fsk_feed(&protocol->decoder.fsk_demod, level, duration, &modem_result);
  *(&value) = modem_result.value;
  *(&count) = modem_result.count;
  if (count > 0) {
    for (size_t i = 0; i < count; i++) {
      rfid_bits_push_bit(protocol->encoded_data, HID_ENCODED_DATA_SIZE, value);
      if (can_be_decoded(protocol->encoded_data)) {
        decode(protocol->encoded_data, protocol->data);
        result = true;
      }
    }
  }

  return result;
}

static void encode(rfid_hidex_state_t *protocol) {
  protocol->encoded_data[0] = HID_PREAMBLE;

  size_t bit_index = 0;
  for (size_t i = 0; i < HID_DECODED_BIT_SIZE; i++) {
    bool bit = rfid_bits_get_bit(protocol->data, i);
    if (bit) {
      rfid_bits_set_bit(protocol->encoded_data, 8 + bit_index, 1);
      rfid_bits_set_bit(protocol->encoded_data, 8 + bit_index + 1, 0);
    } else {
      rfid_bits_set_bit(protocol->encoded_data, 8 + bit_index, 0);
      rfid_bits_set_bit(protocol->encoded_data, 8 + bit_index + 1, 1);
    }
    bit_index += 2;
  }
}

static bool encoder_start(rfid_hidex_state_t *protocol) {
  protocol->encoder.encoded_index = 0;
  protocol->encoder.pulse = 0;
  encode(protocol);

  return true;
}

static rfid_symbol_t encoder_yield(rfid_hidex_state_t *protocol) {
  bool level = 0;
  uint32_t duration = 0;

  if (protocol->encoder.pulse == 0) {
    uint8_t bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoder.encoded_index);

    bool advance = rfid_fsk_osc_next(&protocol->encoder.fsk_osc, bit, &duration);

    if (advance) {
      rfid_bits_increment_index(protocol->encoder.encoded_index, HID_ENCODED_BIT_SIZE);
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

static bool write_data(rfid_hidex_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol->encoded_data, protocol->data);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_FSK2a | RFID_T5577_BITRATE_RF_50 | (6 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.block[4] = rfid_bits_get_bits_32(protocol->encoded_data, 96, 32);
    request->t5577.block[5] = rfid_bits_get_bits_32(protocol->encoded_data, 128, 32);
    request->t5577.block[6] = rfid_bits_get_bits_32(protocol->encoded_data, 160, 32);
    request->t5577.count = 7;
    result = true;
  }
  return result;
}

static void initialize_hid_ex_generic(void *context) {
  rfid_hidex_state_t *protocol = context;
  rfid_fsk_initialize(&protocol->decoder.fsk_demod, (rfid_fsk_config_t){MIN_TIME, 6, MAX_TIME, 5});
  rfid_fsk_osc_initialize(&protocol->encoder.fsk_osc, 8, 10, 50);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_hid_ex_generic(void *state) {
  decoder_start((rfid_hidex_state_t *)state);
}
static bool feed_hid_ex_generic(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_hidex_state_t *)state, level, duration);
}
static uint8_t *data_hid_ex_generic(void *state) {
  return get_data((rfid_hidex_state_t *)state);
}
static bool encode_hid_ex_generic(void *state) {
  return encoder_start((rfid_hidex_state_t *)state);
}
static rfid_symbol_t next_hid_ex_generic(void *state) {
  return encoder_yield((rfid_hidex_state_t *)state);
}
static bool program_hid_ex_generic(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_hidex_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_hid_ex_generic = {
    .info = {.name = "HIDExt",
             .data_size = HID_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_hidex_state_t),
    .initialize = initialize_hid_ex_generic,
    .reset = reset_hid_ex_generic,
    .feed = feed_hid_ex_generic,
    .data = data_hid_ex_generic,
    .encode = encode_hid_ex_generic,
    .next = next_hid_ex_generic,
    .program = program_hid_ex_generic,
};
