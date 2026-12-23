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

static const char *TAG = "RFID_H10301";

#define JITTER_TIME (20)
#define MIN_TIME    (64 - JITTER_TIME)
#define MAX_TIME    (80 + JITTER_TIME)

#define H10301_DECODED_DATA_SIZE     (3)
#define H10301_ENCODED_DATA_SIZE_U32 (3)
#define H10301_ENCODED_DATA_SIZE     (sizeof(uint32_t) * H10301_ENCODED_DATA_SIZE_U32)

#define H10301_BIT_SIZE     (sizeof(uint32_t) * 8)
#define H10301_BIT_MAX_SIZE (H10301_BIT_SIZE * H10301_DECODED_DATA_SIZE)

typedef struct {
  rfid_fsk_demod_t fsk_demod;
} rfid_h10301_decoder_state_t;

typedef struct {
  rfid_fsk_osc_t fsk_osc;
  uint8_t encoded_index;
  uint32_t pulse;
} rfid_h10301_encoder_state_t;

typedef struct {
  rfid_h10301_decoder_state_t decoder;
  rfid_h10301_encoder_state_t encoder;
  uint32_t encoded_data[H10301_ENCODED_DATA_SIZE_U32];
  uint8_t data[H10301_DECODED_DATA_SIZE];
} rfid_h10301_state_t;

static uint8_t *get_data(rfid_h10301_state_t *protocol);
static void decoder_start(rfid_h10301_state_t *protocol);
static void decoder_store_data(rfid_h10301_state_t *protocol, bool data);
static bool can_be_decoded(const uint32_t *card_data);
static void decode(const uint32_t *card_data, uint8_t *decoded_data);
static bool decoder_feed(rfid_h10301_state_t *protocol, bool level, uint32_t duration);
static void write_raw_bit(bool bit, uint8_t position, uint32_t *card_data);
static void write_bit(bool bit, uint8_t position, uint32_t *card_data);
static void encode(const uint8_t *decoded_data, uint8_t *encoded_data);
static bool encoder_start(rfid_h10301_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_h10301_state_t *protocol);
static bool write_data(rfid_h10301_state_t *protocol, void *data);
static void initialize_h10301(void *context);

static uint8_t *get_data(rfid_h10301_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_h10301_state_t *protocol) {
  memset(protocol->encoded_data, 0, sizeof(uint32_t) * 3);
}

static void decoder_store_data(rfid_h10301_state_t *protocol, bool data) {
  protocol->encoded_data[0] =
      (protocol->encoded_data[0] << 1) | ((protocol->encoded_data[1] >> 31) & 1);
  protocol->encoded_data[1] =
      (protocol->encoded_data[1] << 1) | ((protocol->encoded_data[2] >> 31) & 1);
  protocol->encoded_data[2] = (protocol->encoded_data[2] << 1) | data;
}

static bool can_be_decoded(const uint32_t *card_data) {
  const uint8_t *encoded_data = (const uint8_t *)card_data;

  if (*(encoded_data + 3) != 0x1D) {
    return false;
  }

  if ((*card_data >> 10 & 0x3FFF) != 0x1556) {
    return false;
  }

  if ((((*card_data & 0x3FF) << 12) | ((*(card_data + 1) >> 20) & 0xFFF)) != 0x155556) {
    return false;
  }

  uint32_t result = 0;

  for (int8_t i = 9; i >= 0; i--) {
    switch ((*(card_data + 1) >> (2 * i)) & 0b11) {
      case 0b01:
        result = (result << 1) | 0;
        break;
      case 0b10:
        result = (result << 1) | 1;
        break;
      default:
        return false;
        break;
    }
  }

  for (int8_t i = 15; i >= 0; i--) {
    switch ((*(card_data + 2) >> (2 * i)) & 0b11) {
      case 0b01:
        result = (result << 1) | 0;
        break;
      case 0b10:
        result = (result << 1) | 1;
        break;
      default:
        return false;
        break;
    }
  }

  uint8_t parity_sum = 0;
  for (int8_t i = 0; i < 13; i++) {
    if (((result >> i) & 1) == 1) {
      parity_sum++;
    }
  }

  if ((parity_sum % 2) != 1) {
    return false;
  }

  parity_sum = 0;
  for (int8_t i = 13; i < 26; i++) {
    if (((result >> i) & 1) == 1) {
      parity_sum++;
    }
  }

  if ((parity_sum % 2) == 1) {
    return false;
  }

  return true;
}

static void decode(const uint32_t *card_data, uint8_t *decoded_data) {
  uint32_t result = 0;

  for (int8_t i = 9; i >= 0; i--) {
    switch ((*(card_data + 1) >> (2 * i)) & 0b11) {
      case 0b01:
        result = (result << 1) | 0;
        break;
      case 0b10:
        result = (result << 1) | 1;
        break;
      default:
        break;
    }
  }

  for (int8_t i = 15; i >= 0; i--) {
    switch ((*(card_data + 2) >> (2 * i)) & 0b11) {
      case 0b01:
        result = (result << 1) | 0;
        break;
      case 0b10:
        result = (result << 1) | 1;
        break;
      default:
        break;
    }
  }

  uint8_t data[H10301_DECODED_DATA_SIZE] = {
      (uint8_t)(result >> 17), (uint8_t)(result >> 9), (uint8_t)(result >> 1)};

  memcpy(decoded_data, &data, H10301_DECODED_DATA_SIZE);
}

static bool decoder_feed(rfid_h10301_state_t *protocol, bool level, uint32_t duration) {
  bool value;
  uint32_t count;
  bool result = false;

  rfid_fsk_result_t modem_result;
  rfid_fsk_feed(&protocol->decoder.fsk_demod, level, duration, &modem_result);
  *(&value) = modem_result.value;
  *(&count) = modem_result.count;
  if (count > 0) {
    for (size_t i = 0; i < count; i++) {
      decoder_store_data(protocol, value);
      if (can_be_decoded(protocol->encoded_data)) {
        decode(protocol->encoded_data, protocol->data);
        result = true;
        break;
      }
    }
  }

  return result;
}

static void write_raw_bit(bool bit, uint8_t position, uint32_t *card_data) {
  if (bit) {
    card_data[position / H10301_BIT_SIZE] |=
        1UL << (H10301_BIT_SIZE - (position % H10301_BIT_SIZE) - 1);
  } else {
    card_data[position / H10301_BIT_SIZE] &=
        ~(1UL << (H10301_BIT_SIZE - (position % H10301_BIT_SIZE) - 1));
  }
}

static void write_bit(bool bit, uint8_t position, uint32_t *card_data) {
  write_raw_bit(bit, position + 0, card_data);
  write_raw_bit(!bit, position + 1, card_data);
}

static void encode(const uint8_t *decoded_data, uint8_t *encoded_data) {
  uint32_t card_data[H10301_DECODED_DATA_SIZE] = {0, 0, 0};

  uint32_t fc_cn = (decoded_data[0] << 16) | (decoded_data[1] << 8) | decoded_data[2];

  uint8_t even_parity_sum = 0;
  for (int8_t i = 12; i < 24; i++) {
    if (((fc_cn >> i) & 1) == 1) {
      even_parity_sum++;
    }
  }

  uint8_t odd_parity_sum = 1;
  for (int8_t i = 0; i < 12; i++) {
    if (((fc_cn >> i) & 1) == 1) {
      odd_parity_sum++;
    }
  }

  write_raw_bit(0, 0, card_data);
  write_raw_bit(0, 1, card_data);
  write_raw_bit(0, 2, card_data);
  write_raw_bit(1, 3, card_data);
  write_raw_bit(1, 4, card_data);
  write_raw_bit(1, 5, card_data);
  write_raw_bit(0, 6, card_data);
  write_raw_bit(1, 7, card_data);

  write_bit(0, 8, card_data);
  write_bit(0, 10, card_data);
  write_bit(0, 12, card_data);
  write_bit(0, 14, card_data);
  write_bit(0, 16, card_data);
  write_bit(0, 18, card_data);
  write_bit(1, 20, card_data);

  write_bit(0, 22, card_data);
  write_bit(0, 24, card_data);
  write_bit(0, 26, card_data);
  write_bit(0, 28, card_data);
  write_bit(0, 30, card_data);
  write_bit(0, 32, card_data);
  write_bit(0, 34, card_data);
  write_bit(0, 36, card_data);
  write_bit(0, 38, card_data);
  write_bit(0, 40, card_data);
  write_bit(1, 42, card_data);

  write_bit((even_parity_sum % 2), 44, card_data);

  for (uint8_t i = 0; i < 24; i++) {
    write_bit((fc_cn >> (23 - i)) & 1, 46 + (i * 2), card_data);
  }

  write_bit((odd_parity_sum % 2), 94, card_data);

  memcpy(encoded_data, &card_data, H10301_ENCODED_DATA_SIZE);
}

static bool encoder_start(rfid_h10301_state_t *protocol) {
  encode(protocol->data, (uint8_t *)protocol->encoded_data);
  protocol->encoder.encoded_index = 0;
  protocol->encoder.pulse = 0;

  return true;
}

static rfid_symbol_t encoder_yield(rfid_h10301_state_t *protocol) {
  bool level = 0;
  uint32_t duration = 0;

  if (protocol->encoder.pulse == 0) {
    uint8_t bit = (protocol->encoded_data[protocol->encoder.encoded_index / H10301_BIT_SIZE] >>
                   ((H10301_BIT_SIZE - 1) - (protocol->encoder.encoded_index % H10301_BIT_SIZE))) &
                  1;

    bool advance = rfid_fsk_osc_next(&protocol->encoder.fsk_osc, bit, &duration);

    if (advance) {
      protocol->encoder.encoded_index++;
      if (protocol->encoder.encoded_index >= (H10301_BIT_MAX_SIZE)) {
        protocol->encoder.encoded_index = 0;
      }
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

static bool write_data(rfid_h10301_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol->encoded_data, protocol->data);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_FSK2a | RFID_T5577_BITRATE_RF_50 | (3 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = protocol->encoded_data[0];
    request->t5577.block[2] = protocol->encoded_data[1];
    request->t5577.block[3] = protocol->encoded_data[2];
    request->t5577.count = 4;
    result = true;
  }
  return result;
}

static void initialize_h10301(void *context) {
  rfid_h10301_state_t *protocol = context;
  rfid_fsk_initialize(&protocol->decoder.fsk_demod, (rfid_fsk_config_t){MIN_TIME, 6, MAX_TIME, 5});
  rfid_fsk_osc_initialize(&protocol->encoder.fsk_osc, 8, 10, 50);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_h10301(void *state) {
  decoder_start((rfid_h10301_state_t *)state);
}
static bool feed_h10301(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_h10301_state_t *)state, level, duration);
}
static uint8_t *data_h10301(void *state) {
  return get_data((rfid_h10301_state_t *)state);
}
static bool encode_h10301(void *state) {
  return encoder_start((rfid_h10301_state_t *)state);
}
static rfid_symbol_t next_h10301(void *state) {
  return encoder_yield((rfid_h10301_state_t *)state);
}
static bool program_h10301(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_h10301_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_h10301 = {
    .info = {.name = "H10301",
             .data_size = H10301_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_h10301_state_t),
    .initialize = initialize_h10301,
    .reset = reset_h10301,
    .feed = feed_h10301,
    .data = data_h10301,
    .encode = encode_h10301,
    .next = next_h10301,
    .program = program_h10301,
};
