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

static const char *TAG = "RFID_PAC_STANLEY";

#define PAC_STANLEY_ENCODED_BIT_SIZE   (128)
#define PAC_STANLEY_ENCODED_BYTE_SIZE  (((PAC_STANLEY_ENCODED_BIT_SIZE) / 8))
#define PAC_STANLEY_PREAMBLE_BIT_SIZE  (8)
#define PAC_STANLEY_PREAMBLE_BYTE_SIZE (1)
#define PAC_STANLEY_ENCODED_BYTE_FULL_SIZE \
  (PAC_STANLEY_ENCODED_BYTE_SIZE + PAC_STANLEY_PREAMBLE_BYTE_SIZE)
#define PAC_STANLEY_BYTE_LENGTH      (10)
#define PAC_STANLEY_DATA_START_INDEX (8 + (3 * PAC_STANLEY_BYTE_LENGTH) + 1)

#define PAC_STANLEY_DECODED_DATA_SIZE (4)
#define PAC_STANLEY_ENCODED_DATA_SIZE (sizeof(rfid_pacstanley_state_t))

#define PAC_STANLEY_CLOCKS_IN_US (32)
#define PAC_STANLEY_CYCLE_LENGTH (256)
#define PAC_STANLEY_MIN_TIME     (60)
#define PAC_STANLEY_MAX_TIME     (4000)

typedef struct {
  bool inverted;
  bool got_preamble;
  size_t encoded_index;
  uint8_t encoded_data[PAC_STANLEY_ENCODED_BYTE_FULL_SIZE];
  uint8_t data[PAC_STANLEY_DECODED_DATA_SIZE];
} rfid_pacstanley_state_t;

static uint8_t *get_data(rfid_pacstanley_state_t *protocol);
static void decode(rfid_pacstanley_state_t *protocol);
static bool can_be_decoded(rfid_pacstanley_state_t *protocol);
static void decoder_start(rfid_pacstanley_state_t *protocol);
static bool decoder_feed(rfid_pacstanley_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_pacstanley_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_pacstanley_state_t *protocol);
static bool write_data(rfid_pacstanley_state_t *protocol, void *data);
static void initialize_pac_stanley(void *context);

static uint8_t *get_data(rfid_pacstanley_state_t *protocol) {
  return protocol->data;
}

static void decode(rfid_pacstanley_state_t *protocol) {
  uint8_t asciiCardId[8];
  for (size_t idx = 0; idx < 8; idx++) {
    uint8_t byte = rfid_bits_reverse_8_fast(rfid_bits_get_bits(
        protocol->encoded_data, PAC_STANLEY_DATA_START_INDEX + (PAC_STANLEY_BYTE_LENGTH * idx), 8));
    asciiCardId[idx] = byte & 0x7F;
  }

  rfid_bits_parse_hex((char *)asciiCardId, protocol->data, PAC_STANLEY_DECODED_DATA_SIZE);
}

static bool can_be_decoded(rfid_pacstanley_state_t *protocol) {
  if (rfid_bits_get_bits(protocol->encoded_data, 0, 8) != 0b11111111)
    return false;
  if (rfid_bits_get_bit(protocol->encoded_data, 8) != 0)
    return false;
  if (rfid_bits_get_bit(protocol->encoded_data, 9) != 0)
    return false;
  if (rfid_bits_get_bit(protocol->encoded_data, 10) != 1)
    return false;
  if (rfid_bits_get_bits(protocol->encoded_data, 11, 8) != 0b00000010)
    return false;

  if (rfid_bits_get_bits(protocol->encoded_data, 128, 8) != 0b11111111)
    return false;

  uint8_t checksum = 0;
  uint8_t stripped_byte;
  for (size_t idx = 0; idx < 9; idx++) {
    uint8_t byte = rfid_bits_reverse_8_fast(rfid_bits_get_bits(
        protocol->encoded_data, PAC_STANLEY_DATA_START_INDEX + (PAC_STANLEY_BYTE_LENGTH * idx), 8));
    stripped_byte = byte & 0x7F;
    if (rfid_bits_test_parity_32(stripped_byte, RFID_PARITY_ODD) != (byte & 0x80) >> 7) {
      return false;
    }
    if (idx < 8)
      checksum ^= stripped_byte;
  }
  if (stripped_byte != checksum)
    return false;
  return true;
}

static void decoder_start(rfid_pacstanley_state_t *protocol) {
  memset(protocol->data, 0, PAC_STANLEY_DECODED_DATA_SIZE);
  protocol->inverted = false;
  protocol->got_preamble = false;
}

static bool decoder_feed(rfid_pacstanley_state_t *protocol, bool level, uint32_t duration) {
  bool pushed = false;

  if (duration > PAC_STANLEY_MAX_TIME)
    return false;

  uint8_t pulses = (uint8_t)roundf((float)duration / PAC_STANLEY_CYCLE_LENGTH);

  if (pulses >= 9 && !protocol->got_preamble) {
    pulses = 8;
    protocol->got_preamble = true;
    protocol->inverted = !level;
  } else if (pulses >= 9 && protocol->got_preamble) {
    protocol->got_preamble = false;
  } else if (pulses == 0 && duration > PAC_STANLEY_MIN_TIME) {
    pulses = 1;
  }

  if (pulses) {
    for (uint8_t i = 0; i < pulses; i++) {
      rfid_bits_push_bit(
          protocol->encoded_data, PAC_STANLEY_ENCODED_BYTE_FULL_SIZE, level ^ protocol->inverted);
    }
    pushed = true;
  }

  if (pushed && can_be_decoded(protocol)) {
    decode(protocol);
    return true;
  }

  return false;
}

static bool encoder_start(rfid_pacstanley_state_t *protocol) {
  memset(protocol->encoded_data, 0, sizeof(protocol->encoded_data));

  uint8_t idbytes[10];
  idbytes[0] = '2';
  idbytes[1] = '0';

  rfid_bits_print_hex(protocol->data, (char *)&idbytes[2], 8);

  for (size_t i = 0; i < 16; i++)
    protocol->encoded_data[i] = 0x40 >> ((i + 3) % 5 * 2);

  protocol->encoded_data[0] = 0xFF;
  protocol->encoded_data[1] = 0x20;

  uint8_t checksum = 0;
  for (size_t i = 2; i < 13; i++) {
    uint8_t shift = 7 - (i + 3) % 4 * 2;
    uint8_t index = i + (i - 1) / 4;

    uint16_t pattern;
    if (i < 12) {
      pattern = rfid_bits_reverse_8_fast(idbytes[i - 2]);
      pattern |= rfid_bits_test_parity_32(pattern, RFID_PARITY_ODD);
      if (i > 3)
        checksum ^= idbytes[i - 2];
    } else {
      pattern = (rfid_bits_reverse_8_fast(checksum) & 0xFE) |
                (rfid_bits_test_parity_32(checksum, RFID_PARITY_ODD));
    }
    pattern <<= shift;

    protocol->encoded_data[index] |= pattern >> 8 & 0xFF;
    protocol->encoded_data[index + 1] |= pattern & 0xFF;
  }

  protocol->encoded_index = 0;
  return true;
}

static rfid_symbol_t encoder_yield(rfid_pacstanley_state_t *protocol) {
  uint16_t length = PAC_STANLEY_CLOCKS_IN_US;
  bool bit = rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_index);
  rfid_bits_increment_index(protocol->encoded_index, PAC_STANLEY_ENCODED_BIT_SIZE);
  while (rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_index) == bit) {
    length += PAC_STANLEY_CLOCKS_IN_US;
    rfid_bits_increment_index(protocol->encoded_index, PAC_STANLEY_ENCODED_BIT_SIZE);
  }

  return rfid_symbol_make(bit, length);
}

static bool write_data(rfid_pacstanley_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_DIRECT | RFID_T5577_BITRATE_RF_32 | (4 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.block[4] = rfid_bits_get_bits_32(protocol->encoded_data, 96, 32);
    request->t5577.count = 5;
    result = true;
  }
  return result;
}

static void initialize_pac_stanley(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_pac_stanley(void *state) {
  decoder_start((rfid_pacstanley_state_t *)state);
}
static bool feed_pac_stanley(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_pacstanley_state_t *)state, level, duration);
}
static uint8_t *data_pac_stanley(void *state) {
  return get_data((rfid_pacstanley_state_t *)state);
}
static bool encode_pac_stanley(void *state) {
  return encoder_start((rfid_pacstanley_state_t *)state);
}
static rfid_symbol_t next_pac_stanley(void *state) {
  return encoder_yield((rfid_pacstanley_state_t *)state);
}
static bool program_pac_stanley(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_pacstanley_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_pac_stanley = {
    .info = {.name = "PAC/Stanley",
             .data_size = PAC_STANLEY_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_pacstanley_state_t),
    .initialize = initialize_pac_stanley,
    .reset = reset_pac_stanley,
    .feed = feed_pac_stanley,
    .data = data_pac_stanley,
    .encode = encode_pac_stanley,
    .next = next_pac_stanley,
    .program = program_pac_stanley,
};
