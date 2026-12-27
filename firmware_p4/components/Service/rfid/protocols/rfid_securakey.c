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

static const char *TAG = "RFID_SECURAKEY";

#define SECURAKEY_RKKT_ENCODED_FULL_SIZE_BITS (96)
#define SECURAKEY_RKKT_ENCODED_FULL_SIZE_BYTE (12)

#define SECURAKEY_RKKTH_ENCODED_FULL_SIZE_BITS (64)
#define SECURAKEY_RKKTH_ENCODED_FULL_SIZE_BYTE (8)

#define SECURAKEY_DECODED_DATA_SIZE_BITS (48)

#define SECURAKEY_DECODED_DATA_SIZE_BYTES (SECURAKEY_DECODED_DATA_SIZE_BITS / 8)
#define LFRFID_FREQUENCY                  (125000)
#define SECURAKEY_CLOCK_PER_BIT           (40)
#define SECURAKEY_READ_LONG_TIME          (1000000 / (LFRFID_FREQUENCY / SECURAKEY_CLOCK_PER_BIT))
#define SECURAKEY_READ_SHORT_TIME         (SECURAKEY_READ_LONG_TIME / 2)
#define SECURAKEY_READ_JITTER_TIME        (SECURAKEY_READ_SHORT_TIME * 40 / 100)
#define SECURAKEY_READ_SHORT_TIME_LOW     (SECURAKEY_READ_SHORT_TIME - SECURAKEY_READ_JITTER_TIME)
#define SECURAKEY_READ_SHORT_TIME_HIGH    (SECURAKEY_READ_SHORT_TIME + SECURAKEY_READ_JITTER_TIME)
#define SECURAKEY_READ_LONG_TIME_LOW      (SECURAKEY_READ_LONG_TIME - SECURAKEY_READ_JITTER_TIME)
#define SECURAKEY_READ_LONG_TIME_HIGH     (SECURAKEY_READ_LONG_TIME + SECURAKEY_READ_JITTER_TIME)

typedef struct {
  uint8_t data[SECURAKEY_DECODED_DATA_SIZE_BYTES];
  uint8_t RKKT_encoded_data[SECURAKEY_RKKT_ENCODED_FULL_SIZE_BYTE];
  uint8_t RKKTH_encoded_data[SECURAKEY_RKKTH_ENCODED_FULL_SIZE_BYTE];
  uint8_t encoded_data_index;
  bool encoded_polarity;
  rfid_manchester_state_t decoder_manchester_state;
  uint8_t bit_format;
} rfid_securakey_state_t;

static uint8_t *get_data(rfid_securakey_state_t *protocol);
static bool can_be_decoded(rfid_securakey_state_t *protocol);
static void decode(rfid_securakey_state_t *protocol);
static void decoder_start(rfid_securakey_state_t *protocol);
static bool decoder_feed(rfid_securakey_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_securakey_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_securakey_state_t *protocol);
static bool write_data(rfid_securakey_state_t *protocol, void *data);
static void initialize_securakey(void *context);

static uint8_t *get_data(rfid_securakey_state_t *protocol) {
  return protocol->data;
}

static bool can_be_decoded(rfid_securakey_state_t *protocol) {
  if (rfid_bits_get_bits_32(protocol->RKKT_encoded_data, 0, 19) == 0b0111111111000000000) {
    if (rfid_bits_test_parity(
            protocol->RKKT_encoded_data, (rfid_bits_span_t){2, 54}, RFID_MARKER_ZERO, 9)) {
      protocol->bit_format = 0;
      return true;
    }
  } else if (rfid_bits_get_bits_32(protocol->RKKT_encoded_data, 0, 19) == 0b0111111111001011010) {
    if (rfid_bits_test_parity(
            protocol->RKKT_encoded_data, (rfid_bits_span_t){2, 90}, RFID_MARKER_ZERO, 9)) {
      protocol->bit_format = 26;
      return true;
    }
  } else if (rfid_bits_get_bits_32(protocol->RKKT_encoded_data, 0, 19) == 0b0111111111001100000) {
    if (rfid_bits_test_parity(
            protocol->RKKT_encoded_data, (rfid_bits_span_t){2, 90}, RFID_MARKER_ZERO, 9)) {
      protocol->bit_format = 32;
      return true;
    }
  }
  return false;
}

static void decode(rfid_securakey_state_t *protocol) {
  memset(protocol->data, 0, SECURAKEY_DECODED_DATA_SIZE_BYTES);

  if (rfid_bits_get_bits(protocol->RKKT_encoded_data, 13, 6) == 0) {
    ESP_LOGD(TAG, "Plaintext RKKTH detected");
    protocol->bit_format = 0;

    rfid_bits_copy(protocol->data, 16, protocol->RKKT_encoded_data, (rfid_bits_span_t){29, 8});

    rfid_bits_copy(protocol->data, 24, protocol->RKKT_encoded_data, (rfid_bits_span_t){38, 8});
    rfid_bits_copy(protocol->data, 32, protocol->RKKT_encoded_data, (rfid_bits_span_t){47, 8});
    rfid_bits_copy(protocol->data, 40, protocol->RKKT_encoded_data, (rfid_bits_span_t){56, 8});
  } else {
    if (rfid_bits_get_bits(protocol->RKKT_encoded_data, 13, 6) == 26) {
      ESP_LOGD(TAG, "26-bit RKKT detected");
      protocol->bit_format = 26;

      rfid_bits_copy(protocol->data, 8, protocol->RKKT_encoded_data, (rfid_bits_span_t){36, 1});

      rfid_bits_copy(protocol->data, 9, protocol->RKKT_encoded_data, (rfid_bits_span_t){38, 7});
    } else if (rfid_bits_get_bits(protocol->RKKT_encoded_data, 13, 6) == 32) {
      ESP_LOGD(TAG, "32-bit RKKT detected");
      protocol->bit_format = 32;

      rfid_bits_copy(protocol->data, 2, protocol->RKKT_encoded_data, (rfid_bits_span_t){30, 7});

      rfid_bits_copy(protocol->data, 9, protocol->RKKT_encoded_data, (rfid_bits_span_t){38, 7});
    }

    rfid_bits_copy(protocol->data, 16, protocol->RKKT_encoded_data, (rfid_bits_span_t){45, 1});

    rfid_bits_copy(protocol->data, 17, protocol->RKKT_encoded_data, (rfid_bits_span_t){47, 8});
    rfid_bits_copy(protocol->data, 25, protocol->RKKT_encoded_data, (rfid_bits_span_t){56, 7});

    rfid_bits_copy(protocol->data, 32, protocol->RKKT_encoded_data, (rfid_bits_span_t){65, 8});

    rfid_bits_copy(protocol->data, 40, protocol->RKKT_encoded_data, (rfid_bits_span_t){74, 8});
  }
}

static void decoder_start(rfid_securakey_state_t *protocol) {
  memset(protocol->RKKT_encoded_data, 0, SECURAKEY_RKKT_ENCODED_FULL_SIZE_BYTE);
  rfid_manchester_advance(protocol->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &protocol->decoder_manchester_state,
                          NULL);
}

static bool decoder_feed(rfid_securakey_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;
  if (duration > SECURAKEY_READ_SHORT_TIME_LOW && duration < SECURAKEY_READ_SHORT_TIME_HIGH) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (duration > SECURAKEY_READ_LONG_TIME_LOW && duration < SECURAKEY_READ_LONG_TIME_HIGH) {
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
      rfid_bits_push_bit(protocol->RKKT_encoded_data, SECURAKEY_RKKT_ENCODED_FULL_SIZE_BYTE, data);
      if (can_be_decoded(protocol)) {
        decode(protocol);
        result = true;
      }
    }
  }
  return result;
}

static bool encoder_start(rfid_securakey_state_t *protocol) {
  memset(protocol->RKKTH_encoded_data, 0, SECURAKEY_RKKTH_ENCODED_FULL_SIZE_BYTE);
  memset(protocol->RKKT_encoded_data, 0, SECURAKEY_RKKT_ENCODED_FULL_SIZE_BYTE);
  if (rfid_bits_get_bits_16(protocol->data, 0, 16) == 0) {
    rfid_bits_set_bits(protocol->RKKTH_encoded_data, 0, 0b01111111, 8);
    rfid_bits_set_bits(protocol->RKKTH_encoded_data, 8, 0b110, 3);

    rfid_bits_copy(protocol->RKKTH_encoded_data, 29, protocol->data, (rfid_bits_span_t){16, 8});

    rfid_bits_copy(protocol->RKKTH_encoded_data, 38, protocol->data, (rfid_bits_span_t){24, 8});
    rfid_bits_copy(protocol->RKKTH_encoded_data, 47, protocol->data, (rfid_bits_span_t){32, 8});
    rfid_bits_copy(protocol->RKKTH_encoded_data, 56, protocol->data, (rfid_bits_span_t){40, 8});
  } else {
    rfid_bits_set_bits(protocol->RKKT_encoded_data, 0, 0b01111111, 8);
    rfid_bits_set_bits(protocol->RKKT_encoded_data, 8, 0b11001, 5);
    if (rfid_bits_get_bits(protocol->data, 0, 8) == 0) {
      protocol->bit_format = 26;

      rfid_bits_set_bits(protocol->RKKT_encoded_data, 13, protocol->bit_format, 6);

      if (!rfid_bits_test_parity(protocol->data, (rfid_bits_span_t){8, 12}, RFID_PARITY_ODD, 12)) {
        rfid_bits_set_bit(protocol->RKKT_encoded_data, 35, 1);
      }
      if (rfid_bits_test_parity(protocol->data, (rfid_bits_span_t){20, 12}, RFID_PARITY_ODD, 12)) {
        rfid_bits_set_bit(protocol->RKKT_encoded_data, 63, 1);
      }

      rfid_bits_copy(protocol->RKKT_encoded_data, 36, protocol->data, (rfid_bits_span_t){8, 1});

      rfid_bits_copy(protocol->RKKT_encoded_data, 38, protocol->data, (rfid_bits_span_t){9, 7});
    } else {
      protocol->bit_format = 32;

      rfid_bits_set_bits(protocol->RKKT_encoded_data, 13, protocol->bit_format, 6);

      if (!rfid_bits_test_parity(protocol->data, (rfid_bits_span_t){2, 15}, RFID_PARITY_ODD, 15)) {
        rfid_bits_set_bit(protocol->RKKT_encoded_data, 29, 1);
      }
      if (rfid_bits_test_parity(protocol->data, (rfid_bits_span_t){17, 15}, RFID_PARITY_ODD, 15)) {
        rfid_bits_set_bit(protocol->RKKT_encoded_data, 63, 1);
      }

      rfid_bits_copy(protocol->RKKT_encoded_data, 30, protocol->data, (rfid_bits_span_t){2, 7});

      rfid_bits_copy(protocol->RKKT_encoded_data, 38, protocol->data, (rfid_bits_span_t){3, 7});
    }

    rfid_bits_copy(protocol->RKKT_encoded_data, 45, protocol->data, (rfid_bits_span_t){16, 1});

    rfid_bits_copy(protocol->RKKT_encoded_data, 47, protocol->data, (rfid_bits_span_t){17, 8});
    rfid_bits_copy(protocol->RKKT_encoded_data, 56, protocol->data, (rfid_bits_span_t){25, 7});

    rfid_bits_copy(protocol->RKKT_encoded_data, 65, protocol->data, (rfid_bits_span_t){32, 8});

    rfid_bits_copy(protocol->RKKT_encoded_data, 74, protocol->data, (rfid_bits_span_t){40, 8});
  }

  protocol->encoded_data_index = 0;
  protocol->encoded_polarity = true;
  return true;
}

static rfid_symbol_t encoder_yield(rfid_securakey_state_t *protocol) {
  if (rfid_bits_get_bits_16(protocol->data, 0, 16) == 0) {
    bool level = rfid_bits_get_bit(protocol->RKKTH_encoded_data, protocol->encoded_data_index);
    uint32_t duration = SECURAKEY_CLOCK_PER_BIT / 2;
    if (protocol->encoded_polarity) {
      protocol->encoded_polarity = false;
    } else {
      level = !level;
      protocol->encoded_polarity = true;
      rfid_bits_increment_index(protocol->encoded_data_index,
                                SECURAKEY_RKKTH_ENCODED_FULL_SIZE_BITS);
    }
    return rfid_symbol_make(level, duration);
  } else {
    bool level = rfid_bits_get_bit(protocol->RKKT_encoded_data, protocol->encoded_data_index);
    uint32_t duration = SECURAKEY_CLOCK_PER_BIT / 2;
    if (protocol->encoded_polarity) {
      protocol->encoded_polarity = false;
    } else {
      level = !level;
      protocol->encoded_polarity = true;
      rfid_bits_increment_index(protocol->encoded_data_index,
                                SECURAKEY_RKKT_ENCODED_FULL_SIZE_BITS);
    }
    return rfid_symbol_make(level, duration);
  }
}

static bool write_data(rfid_securakey_state_t *protocol, void *data) {
  encoder_start(protocol);
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  if (rfid_bits_get_bits_16(protocol->data, 0, 16) == 0) {
    if (request->target == RFID_PROGRAM_T5577) {
      request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_40 |
                                 (2 << RFID_T5577_MAXBLOCK_SHIFT));
      request->t5577.block[1] = rfid_bits_get_bits_32(protocol->RKKTH_encoded_data, 0, 32);
      request->t5577.block[2] = rfid_bits_get_bits_32(protocol->RKKTH_encoded_data, 32, 32);
      request->t5577.count = 3;
      result = true;
    } else if (request->target == RFID_PROGRAM_EM4305) {
      request->em4305.word[4] = (RFID_EM4305_MODULATION_MANCHESTER | RFID_EM4305_SET_BITRATE(40) |
                                 (6 << RFID_EM4305_MAXBLOCK_SHIFT));
      uint32_t encoded_data_reversed[2] = {0};
      for (uint8_t i = 0; i < 64; i++) {
        encoded_data_reversed[i / 32] =
            (encoded_data_reversed[i / 32] << 1) |
            (rfid_bits_get_bit(protocol->RKKTH_encoded_data, (63 - i)) & 1);
      }
      request->em4305.word[5] = encoded_data_reversed[1];
      request->em4305.word[6] = encoded_data_reversed[0];
      request->em4305.mask = 0x70;
      result = true;
    }
  } else {
    if (request->target == RFID_PROGRAM_T5577) {
      request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_40 |
                                 (3 << RFID_T5577_MAXBLOCK_SHIFT));
      request->t5577.block[1] = rfid_bits_get_bits_32(protocol->RKKT_encoded_data, 0, 32);
      request->t5577.block[2] = rfid_bits_get_bits_32(protocol->RKKT_encoded_data, 32, 32);
      request->t5577.block[3] = rfid_bits_get_bits_32(protocol->RKKT_encoded_data, 64, 32);
      request->t5577.count = 4;
      result = true;
    } else if (request->target == RFID_PROGRAM_EM4305) {
      request->em4305.word[4] = (RFID_EM4305_MODULATION_MANCHESTER | RFID_EM4305_SET_BITRATE(40) |
                                 (7 << RFID_EM4305_MAXBLOCK_SHIFT));
      uint32_t encoded_data_reversed[3] = {0};
      for (uint8_t i = 0; i < 96; i++) {
        encoded_data_reversed[i / 32] =
            (encoded_data_reversed[i / 32] << 1) |
            (rfid_bits_get_bit(protocol->RKKT_encoded_data, (95 - i)) & 1);
      }
      request->em4305.word[5] = encoded_data_reversed[2];
      request->em4305.word[6] = encoded_data_reversed[1];
      request->em4305.word[7] = encoded_data_reversed[0];
      request->em4305.mask = 0xF0;
      result = true;
    }
  }
  return result;
}

static void initialize_securakey(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_securakey(void *state) {
  decoder_start((rfid_securakey_state_t *)state);
}
static bool feed_securakey(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_securakey_state_t *)state, level, duration);
}
static uint8_t *data_securakey(void *state) {
  return get_data((rfid_securakey_state_t *)state);
}
static bool encode_securakey(void *state) {
  return encoder_start((rfid_securakey_state_t *)state);
}
static rfid_symbol_t next_securakey(void *state) {
  return encoder_yield((rfid_securakey_state_t *)state);
}
static bool program_securakey(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_securakey_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_securakey = {
    .info = {.name = "Radio Key",
             .data_size = SECURAKEY_DECODED_DATA_SIZE_BYTES,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_securakey_state_t),
    .initialize = initialize_securakey,
    .reset = reset_securakey,
    .feed = feed_securakey,
    .data = data_securakey,
    .encode = encode_securakey,
    .next = next_securakey,
    .program = program_securakey,
};
