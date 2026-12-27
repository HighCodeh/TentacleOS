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

static const char *TAG = "RFID_GALLAGHER";

#define GALLAGHER_CLOCK_PER_BIT (32)

#define GALLAGHER_ENCODED_BIT_SIZE   (96)
#define GALLAGHER_ENCODED_BYTE_SIZE  ((GALLAGHER_ENCODED_BIT_SIZE) / 8)
#define GALLAGHER_PREAMBLE_BIT_SIZE  (16)
#define GALLAGHER_PREAMBLE_BYTE_SIZE ((GALLAGHER_PREAMBLE_BIT_SIZE) / 8)
#define GALLAGHER_ENCODED_BYTE_FULL_SIZE \
  (GALLAGHER_ENCODED_BYTE_SIZE + GALLAGHER_PREAMBLE_BYTE_SIZE)
#define GALLAGHER_DECODED_DATA_SIZE 8

#define GALLAGHER_READ_SHORT_TIME  (128)
#define GALLAGHER_READ_LONG_TIME   (256)
#define GALLAGHER_READ_JITTER_TIME (60)

#define GALLAGHER_READ_SHORT_TIME_LOW  (GALLAGHER_READ_SHORT_TIME - GALLAGHER_READ_JITTER_TIME)
#define GALLAGHER_READ_SHORT_TIME_HIGH (GALLAGHER_READ_SHORT_TIME + GALLAGHER_READ_JITTER_TIME)
#define GALLAGHER_READ_LONG_TIME_LOW   (GALLAGHER_READ_LONG_TIME - GALLAGHER_READ_JITTER_TIME)
#define GALLAGHER_READ_LONG_TIME_HIGH  (GALLAGHER_READ_LONG_TIME + GALLAGHER_READ_JITTER_TIME)

typedef struct {
  uint8_t data[GALLAGHER_DECODED_DATA_SIZE];
  uint8_t encoded_data[GALLAGHER_ENCODED_BYTE_FULL_SIZE];

  uint8_t encoded_data_index;
  bool encoded_polarity;

  rfid_manchester_state_t decoder_manchester_state;
} rfid_gallagher_state_t;

static uint8_t *get_data(rfid_gallagher_state_t *protocol);
static void scramble(uint8_t *data, size_t length);
static void descramble(uint8_t *data, size_t length);
static void decode(rfid_gallagher_state_t *protocol);
static bool can_be_decoded(rfid_gallagher_state_t *protocol);
static void decoder_start(rfid_gallagher_state_t *protocol);
static bool decoder_feed(rfid_gallagher_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_gallagher_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_gallagher_state_t *protocol);
static bool write_data(rfid_gallagher_state_t *protocol, void *data);
static void initialize_gallagher(void *context);

static uint8_t *get_data(rfid_gallagher_state_t *protocol) {
  return protocol->data;
}

static void scramble(uint8_t *data, size_t length) {
  const uint8_t lut[] = {
      0xa3, 0xb0, 0x80, 0xc6, 0xb2, 0xf4, 0x5c, 0x6c, 0x81, 0xf1, 0xbb, 0xeb, 0x55, 0x67, 0x3c,
      0x05, 0x1a, 0x0e, 0x61, 0xf6, 0x22, 0xce, 0xaa, 0x8f, 0xbd, 0x3b, 0x1f, 0x5e, 0x44, 0x04,
      0x51, 0x2e, 0x4d, 0x9a, 0x84, 0xea, 0xf8, 0x66, 0x74, 0x29, 0x7f, 0x70, 0xd8, 0x31, 0x7a,
      0x6d, 0xa4, 0x00, 0x82, 0xb9, 0x5f, 0xb4, 0x16, 0xab, 0xff, 0xc2, 0x39, 0xdc, 0x19, 0x65,
      0x57, 0x7c, 0x20, 0xfa, 0x5a, 0x49, 0x13, 0xd0, 0xfb, 0xa8, 0x91, 0x73, 0xb1, 0x33, 0x18,
      0xbe, 0x21, 0x72, 0x48, 0xb6, 0xdb, 0xa0, 0x5d, 0xcc, 0xe6, 0x17, 0x27, 0xe5, 0xd4, 0x53,
      0x42, 0xf3, 0xdd, 0x7b, 0x24, 0xac, 0x2b, 0x58, 0x1e, 0xa7, 0xe7, 0x86, 0x40, 0xd3, 0x98,
      0x97, 0x71, 0xcb, 0x3a, 0x0f, 0x01, 0x9b, 0x6e, 0x1b, 0xfc, 0x34, 0xa6, 0xda, 0x07, 0x0c,
      0xae, 0x37, 0xca, 0x54, 0xfd, 0x26, 0xfe, 0x0a, 0x45, 0xa2, 0x2a, 0xc4, 0x12, 0x0d, 0xf5,
      0x4f, 0x69, 0xe0, 0x8a, 0x77, 0x60, 0x3f, 0x99, 0x95, 0xd2, 0x38, 0x36, 0x62, 0xb7, 0x32,
      0x7e, 0x79, 0xc0, 0x46, 0x93, 0x2f, 0xa5, 0xba, 0x5b, 0xaf, 0x52, 0x1d, 0xc3, 0x75, 0xcf,
      0xd6, 0x4c, 0x83, 0xe8, 0x3d, 0x30, 0x4e, 0xbc, 0x08, 0x2d, 0x09, 0x06, 0xd9, 0x25, 0x9e,
      0x89, 0xf2, 0x96, 0x88, 0xc1, 0x8c, 0x94, 0x0b, 0x28, 0xf0, 0x47, 0x63, 0xd5, 0xb3, 0x68,
      0x56, 0x9c, 0xf9, 0x6f, 0x41, 0x50, 0x85, 0x8b, 0x9d, 0x59, 0xbf, 0x9f, 0xe2, 0x8e, 0x6a,
      0x11, 0x23, 0xa1, 0xcd, 0xb5, 0x7d, 0xc7, 0xa9, 0xc8, 0xef, 0xdf, 0x02, 0xb8, 0x03, 0x6b,
      0x35, 0x3e, 0x2c, 0x76, 0xc9, 0xde, 0x1c, 0x4b, 0xd1, 0xed, 0x14, 0xc5, 0xad, 0xe9, 0x64,
      0x4a, 0xec, 0x8d, 0xf7, 0x10, 0x43, 0x78, 0x15, 0x87, 0xe4, 0xd7, 0x92, 0xe1, 0xee, 0xe3,
      0x90};
  for (size_t i = 0; i < length; i++) {
    data[i] = lut[data[i]];
  }
}

static void descramble(uint8_t *data, size_t length) {
  const uint8_t lut[] = {
      0x2f, 0x6e, 0xdd, 0xdf, 0x1d, 0x0f, 0xb0, 0x76, 0xad, 0xaf, 0x7f, 0xbb, 0x77, 0x85, 0x11,
      0x6d, 0xf4, 0xd2, 0x84, 0x42, 0xeb, 0xf7, 0x34, 0x55, 0x4a, 0x3a, 0x10, 0x71, 0xe7, 0xa1,
      0x62, 0x1a, 0x3e, 0x4c, 0x14, 0xd3, 0x5e, 0xb2, 0x7d, 0x56, 0xbc, 0x27, 0x82, 0x60, 0xe3,
      0xae, 0x1f, 0x9b, 0xaa, 0x2b, 0x95, 0x49, 0x73, 0xe1, 0x92, 0x79, 0x91, 0x38, 0x6c, 0x19,
      0x0e, 0xa9, 0xe2, 0x8d, 0x66, 0xc7, 0x5a, 0xf5, 0x1c, 0x80, 0x99, 0xbe, 0x4e, 0x41, 0xf0,
      0xe8, 0xa6, 0x20, 0xab, 0x87, 0xc8, 0x1e, 0xa0, 0x59, 0x7b, 0x0c, 0xc3, 0x3c, 0x61, 0xcc,
      0x40, 0x9e, 0x06, 0x52, 0x1b, 0x32, 0x8c, 0x12, 0x93, 0xbf, 0xef, 0x3b, 0x25, 0x0d, 0xc2,
      0x88, 0xd1, 0xe0, 0x07, 0x2d, 0x70, 0xc6, 0x29, 0x6a, 0x4d, 0x47, 0x26, 0xa3, 0xe4, 0x8b,
      0xf6, 0x97, 0x2c, 0x5d, 0x3d, 0xd7, 0x96, 0x28, 0x02, 0x08, 0x30, 0xa7, 0x22, 0xc9, 0x65,
      0xf8, 0xb7, 0xb4, 0x8a, 0xca, 0xb9, 0xf2, 0xd0, 0x17, 0xff, 0x46, 0xfb, 0x9a, 0xba, 0x8f,
      0xb6, 0x69, 0x68, 0x8e, 0x21, 0x6f, 0xc4, 0xcb, 0xb3, 0xce, 0x51, 0xd4, 0x81, 0x00, 0x2e,
      0x9c, 0x74, 0x63, 0x45, 0xd9, 0x16, 0x35, 0x5f, 0xed, 0x78, 0x9f, 0x01, 0x48, 0x04, 0xc1,
      0x33, 0xd6, 0x4f, 0x94, 0xde, 0x31, 0x9d, 0x0a, 0xac, 0x18, 0x4b, 0xcd, 0x98, 0xb8, 0x37,
      0xa2, 0x83, 0xec, 0x03, 0xd8, 0xda, 0xe5, 0x7a, 0x6b, 0x53, 0xd5, 0x15, 0xa4, 0x43, 0xe9,
      0x90, 0x67, 0x58, 0xc0, 0xa5, 0xfa, 0x2a, 0xb1, 0x75, 0x50, 0x39, 0x5c, 0xe6, 0xdc, 0x89,
      0xfc, 0xcf, 0xfe, 0xf9, 0x57, 0x54, 0x64, 0xa8, 0xee, 0x23, 0x0b, 0xf1, 0xea, 0xfd, 0xdb,
      0xbd, 0x09, 0xb5, 0x5b, 0x05, 0x86, 0x13, 0xf3, 0x24, 0xc5, 0x3f, 0x44, 0x72, 0x7c, 0x7e,
      0x36};

  for (size_t i = 0; i < length; i++) {
    data[i] = lut[data[i]];
  }
}

static void decode(rfid_gallagher_state_t *protocol) {
  rfid_bits_remove_bit_every_nth(protocol->encoded_data, 16, 9 * 8, 9);
  descramble(protocol->encoded_data + 2, 8);

  rfid_bits_set_bits(protocol->data, 0, (protocol->encoded_data[5] & 0x1E) >> 1, 4);

  rfid_bits_set_bits(protocol->data, 4, (protocol->encoded_data[9] & 0x0F), 4);

  uint32_t fc = (protocol->encoded_data[7] & 0x0F) << 12 | protocol->encoded_data[3] << 4 |
                ((protocol->encoded_data[9] >> 4) & 0x0F);
  protocol->data[3] = (uint8_t)fc;
  protocol->data[2] = (uint8_t)(fc >>= 8);
  protocol->data[1] = (uint8_t)(fc >>= 8);

  uint32_t card = protocol->encoded_data[2] << 16 | (protocol->encoded_data[6] & 0x1F) << 11 |
                  protocol->encoded_data[4] << 3 | (protocol->encoded_data[5] & 0xE0) >> 5;
  protocol->data[7] = (uint8_t)card;
  protocol->data[6] = (uint8_t)(card >>= 8);
  protocol->data[5] = (uint8_t)(card >>= 8);
  protocol->data[4] = (uint8_t)(card >>= 8);
}

static bool can_be_decoded(rfid_gallagher_state_t *protocol) {
  if (rfid_bits_get_bits_16(protocol->encoded_data, 0, 16) != 0b0111111111101010)
    return false;

  if (rfid_bits_get_bits_16(protocol->encoded_data, 96, 16) != 0b0111111111101010)
    return false;

  uint8_t checksum_arr[8] = {0};
  for (int i = 0, pos = 0; i < 8; i++) {
    pos = 16 + (9 * i);
    checksum_arr[i] = rfid_bits_get_bits(protocol->encoded_data, pos, 8);
  }
  uint8_t crc = rfid_bits_get_bits(protocol->encoded_data, 16 + (9 * 8), 8);
  uint8_t calc_crc = rfid_bits_crc8(checksum_arr,
                                    8,
                                    (rfid_bits_crc_config_t){.polynomial = 0x7,
                                                             .initial = 0x2c,
                                                             .reflect_input = false,
                                                             .reflect_output = false,
                                                             .xor_out = 0x00});

  if (crc != calc_crc)
    return false;

  return true;
}

static void decoder_start(rfid_gallagher_state_t *protocol) {
  memset(protocol->encoded_data, 0, GALLAGHER_ENCODED_BYTE_FULL_SIZE);
  rfid_manchester_advance(protocol->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &protocol->decoder_manchester_state,
                          NULL);
}

static bool decoder_feed(rfid_gallagher_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;

  if (duration > GALLAGHER_READ_SHORT_TIME_LOW && duration < GALLAGHER_READ_SHORT_TIME_HIGH) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (duration > GALLAGHER_READ_LONG_TIME_LOW && duration < GALLAGHER_READ_LONG_TIME_HIGH) {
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
      rfid_bits_push_bit(protocol->encoded_data, GALLAGHER_ENCODED_BYTE_FULL_SIZE, data);

      if (can_be_decoded(protocol)) {
        decode(protocol);
        result = true;
      }
    }
  }

  return result;
}

static bool encoder_start(rfid_gallagher_state_t *protocol) {
  rfid_bits_set_bits(protocol->encoded_data, 0, 0b01111111, 8);
  rfid_bits_set_bits(protocol->encoded_data, 8, 0b11101010, 8);

  uint8_t rc = rfid_bits_get_bits(protocol->data, 0, 4);
  uint8_t il = rfid_bits_get_bits(protocol->data, 4, 4);
  uint32_t fc = rfid_bits_get_bits_32(protocol->data, 8, 24);
  uint32_t cn = rfid_bits_get_bits_32(protocol->data, 32, 32);

  uint8_t payload[8] = {0};
  payload[0] = (cn & 0xffffff) >> 16;
  payload[1] = (fc & 0xfff) >> 4;
  payload[2] = (cn & 0x7ff) >> 3;
  payload[3] = (cn & 0x7) << 5 | (rc & 0xf) << 1;
  payload[4] = (cn & 0xffff) >> 11;
  payload[5] = (fc & 0xffff) >> 12;
  payload[6] = 0;
  payload[7] = (fc & 0xf) << 4 | (il & 0xf);

  scramble(payload, 8);

  for (int i = 0; i < 8; i++) {
    rfid_bits_set_bits(protocol->encoded_data, 16 + (i * 9), payload[i], 8);

    rfid_bits_set_bit(protocol->encoded_data, 16 + (i * 9) + 8, !(payload[i] & 0x1));
  }

  uint8_t crc = rfid_bits_crc8(payload,
                               8,
                               (rfid_bits_crc_config_t){.polynomial = 0x7,
                                                        .initial = 0x2c,
                                                        .reflect_input = false,
                                                        .reflect_output = false,
                                                        .xor_out = 0x00});
  rfid_bits_set_bits(protocol->encoded_data, 16 + (9 * 8), crc, 8);

  return true;
}

static rfid_symbol_t encoder_yield(rfid_gallagher_state_t *protocol) {
  bool level = rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_data_index);
  uint32_t duration = GALLAGHER_CLOCK_PER_BIT / 2;

  if (protocol->encoded_polarity) {
    protocol->encoded_polarity = false;
  } else {
    level = !level;

    protocol->encoded_polarity = true;
    rfid_bits_increment_index(protocol->encoded_data_index, GALLAGHER_ENCODED_BIT_SIZE);
  }

  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_gallagher_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_32 |
                               (3 << RFID_T5577_MAXBLOCK_SHIFT));
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.count = 4;
    result = true;
  } else if (request->target == RFID_PROGRAM_EM4305) {
    request->em4305.word[4] = (RFID_EM4305_MODULATION_MANCHESTER | RFID_EM4305_SET_BITRATE(32) |
                               (7 << RFID_EM4305_MAXBLOCK_SHIFT));
    uint32_t encoded_data_reversed[3] = {0};
    for (uint8_t i = 0; i < (32 * 3); i++) {
      encoded_data_reversed[i / 32] =
          (encoded_data_reversed[i / 32] << 1) |
          (rfid_bits_get_bit(protocol->encoded_data, ((32 * 3) - i)) & 1);
    }
    request->em4305.word[5] = encoded_data_reversed[2];
    request->em4305.word[6] = encoded_data_reversed[1];
    request->em4305.word[7] = encoded_data_reversed[0];
    request->em4305.mask = 0xF0;
    result = true;
  }
  return result;
}

static void initialize_gallagher(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_gallagher(void *state) {
  decoder_start((rfid_gallagher_state_t *)state);
}
static bool feed_gallagher(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_gallagher_state_t *)state, level, duration);
}
static uint8_t *data_gallagher(void *state) {
  return get_data((rfid_gallagher_state_t *)state);
}
static bool encode_gallagher(void *state) {
  return encoder_start((rfid_gallagher_state_t *)state);
}
static rfid_symbol_t next_gallagher(void *state) {
  return encoder_yield((rfid_gallagher_state_t *)state);
}
static bool program_gallagher(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_gallagher_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_gallagher = {
    .info = {.name = "Gallagher",
             .data_size = GALLAGHER_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_gallagher_state_t),
    .initialize = initialize_gallagher,
    .reset = reset_gallagher,
    .feed = feed_gallagher,
    .data = data_gallagher,
    .encode = encode_gallagher,
    .next = next_gallagher,
    .program = program_gallagher,
};
