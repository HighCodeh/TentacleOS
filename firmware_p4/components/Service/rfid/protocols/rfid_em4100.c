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

static const char *TAG = "RFID_EM4100";

typedef uint64_t rfid_em4100_decoded_data_state_t;
typedef uint64_t rfid_em4100_epilogue_state_t;

#define EM_HEADER_POS  (55)
#define EM_HEADER_MASK (0x1FFLLU << EM_HEADER_POS)

#define EM_FIRST_ROW_POS (50)

#define EM_ROW_COUNT          (10)
#define EM_COLUMN_COUNT       (4)
#define EM_BITS_PER_ROW_COUNT (EM_COLUMN_COUNT + 1)

#define EM_COLUMN_POS (4)
#define EM_STOP_POS   (0)
#define EM_STOP_MASK  (0x1LLU << EM_STOP_POS)

#define EM_HEADER_AND_STOP_MASK (EM_HEADER_MASK | EM_STOP_MASK)
#define EM_HEADER_AND_STOP_DATA (EM_HEADER_MASK)

#define EM4100_DECODED_DATA_SIZE (5)
#define EM4100_ENCODED_DATA_SIZE (sizeof(rfid_em4100_decoded_data_state_t))

#define EM_READ_SHORT_TIME_BASE  (256)
#define EM_READ_LONG_TIME_BASE   (512)
#define EM_READ_JITTER_TIME_BASE (100)

#define EM_ENCODED_DATA_HEADER (0xFF80000000000000ULL)

typedef struct {
  uint8_t data[EM4100_DECODED_DATA_SIZE];

  rfid_em4100_decoded_data_state_t encoded_data;
  rfid_em4100_epilogue_state_t encoded_epilogue;
  uint8_t encoded_data_index;
  bool encoded_polarity;

  rfid_manchester_state_t decoder_manchester_state;
  uint8_t clock_per_bit;
} rfid_em4100_state_t;

static uint16_t get_time_divisor(rfid_em4100_state_t *proto);
static uint32_t get_t5577_bitrate(rfid_em4100_state_t *proto);
static uint32_t get_em4305_bitrate(rfid_em4100_state_t *proto);
static uint16_t get_short_time_low(rfid_em4100_state_t *proto);
static uint16_t get_short_time_high(rfid_em4100_state_t *proto);
static uint16_t get_long_time_low(rfid_em4100_state_t *proto);
static uint16_t get_long_time_high(rfid_em4100_state_t *proto);
static uint8_t *get_data(rfid_em4100_state_t *proto);
static void em4100_decode(const uint8_t *encoded_data,
                          const uint8_t encoded_data_size,
                          uint8_t *decoded_data,
                          const uint8_t decoded_data_size);
static bool em4100_can_be_decoded(const uint8_t *encoded_data,
                                  const uint8_t encoded_data_size,
                                  const uint8_t *encoded_epilogue);
static void decoder_start(rfid_em4100_state_t *proto);
static bool decoder_feed(rfid_em4100_state_t *proto, bool level, uint32_t duration);
static void
em4100_write_nibble(bool low_nibble, uint8_t data, rfid_em4100_decoded_data_state_t *encoded_data);
static bool encoder_start(rfid_em4100_state_t *proto);
static rfid_symbol_t encoder_yield(rfid_em4100_state_t *proto);
static bool write_data(rfid_em4100_state_t *protocol, void *data);
static void initialize_em4100(void *context);
static void initialize_em4100_32(void *context);
static void initialize_em4100_16(void *context);

static uint16_t get_time_divisor(rfid_em4100_state_t *proto) {
  switch (proto->clock_per_bit) {
    case 64:
      return 1;
    case 32:
      return 2;
    case 16:
      return 4;
    default:
      return 1;
  }
}

static uint32_t get_t5577_bitrate(rfid_em4100_state_t *proto) {
  switch (proto->clock_per_bit) {
    case 64:
      return RFID_T5577_BITRATE_RF_64;
    case 32:
      return RFID_T5577_BITRATE_RF_32;
    case 16:
      return RFID_T5577_BITRATE_RF_16;
    default:
      return RFID_T5577_BITRATE_RF_64;
  }
}

static uint32_t get_em4305_bitrate(rfid_em4100_state_t *proto) {
  switch (proto->clock_per_bit) {
    case 64:
      return RFID_EM4305_SET_BITRATE(64);
    case 32:
      return RFID_EM4305_SET_BITRATE(32);
    case 16:
      return RFID_EM4305_SET_BITRATE(16);
    default:
      return RFID_EM4305_SET_BITRATE(64);
  }
}

static uint16_t get_short_time_low(rfid_em4100_state_t *proto) {
  return EM_READ_SHORT_TIME_BASE / get_time_divisor(proto) -
         EM_READ_JITTER_TIME_BASE / get_time_divisor(proto);
}

static uint16_t get_short_time_high(rfid_em4100_state_t *proto) {
  return EM_READ_SHORT_TIME_BASE / get_time_divisor(proto) +
         EM_READ_JITTER_TIME_BASE / get_time_divisor(proto);
}

static uint16_t get_long_time_low(rfid_em4100_state_t *proto) {
  return EM_READ_LONG_TIME_BASE / get_time_divisor(proto) -
         EM_READ_JITTER_TIME_BASE / get_time_divisor(proto);
}

static uint16_t get_long_time_high(rfid_em4100_state_t *proto) {
  return EM_READ_LONG_TIME_BASE / get_time_divisor(proto) +
         EM_READ_JITTER_TIME_BASE / get_time_divisor(proto);
}

static uint8_t *get_data(rfid_em4100_state_t *proto) {
  return proto->data;
}

static void em4100_decode(const uint8_t *encoded_data,
                          const uint8_t encoded_data_size,
                          uint8_t *decoded_data,
                          const uint8_t decoded_data_size) {
  assert(decoded_data_size >= EM4100_DECODED_DATA_SIZE);
  assert(encoded_data_size >= EM4100_ENCODED_DATA_SIZE);

  uint8_t decoded_data_index = 0;
  rfid_em4100_decoded_data_state_t card_data =
      *((rfid_em4100_decoded_data_state_t *)(encoded_data));

  memset(decoded_data, 0, decoded_data_size);

  for (uint8_t i = 0; i < 9; i++) {
    card_data = card_data << 1;
  }

  uint8_t value = 0;
  for (uint8_t r = 0; r < EM_ROW_COUNT; r++) {
    uint8_t nibble = 0;
    for (uint8_t i = 0; i < 5; i++) {
      if (i < 4)
        nibble = (nibble << 1) | (card_data & (1LLU << 63) ? 1 : 0);
      card_data = card_data << 1;
    }
    value = (value << 4) | nibble;
    if (r % 2) {
      decoded_data[decoded_data_index] |= value;
      decoded_data_index++;
      value = 0;
    }
  }
}

static bool em4100_can_be_decoded(const uint8_t *encoded_data,
                                  const uint8_t encoded_data_size,
                                  const uint8_t *encoded_epilogue) {
  assert(encoded_data_size >= EM4100_ENCODED_DATA_SIZE);
  const rfid_em4100_decoded_data_state_t *card_data =
      (rfid_em4100_decoded_data_state_t *)encoded_data;
  const rfid_em4100_epilogue_state_t *epilogue = (rfid_em4100_epilogue_state_t *)encoded_epilogue;

  if ((*epilogue & EM_ENCODED_DATA_HEADER) != EM_ENCODED_DATA_HEADER)
    return false;

  if ((*card_data & EM_HEADER_AND_STOP_MASK) != EM_HEADER_AND_STOP_DATA)
    return false;

  for (uint8_t i = 0; i < EM_ROW_COUNT; i++) {
    uint8_t parity_sum = 0;

    for (uint8_t j = 0; j < EM_BITS_PER_ROW_COUNT; j++) {
      parity_sum += (*card_data >> (EM_FIRST_ROW_POS - i * EM_BITS_PER_ROW_COUNT + j)) & 1;
    }

    if (parity_sum % 2) {
      return false;
    }
  }

  for (uint8_t i = 0; i < EM_COLUMN_COUNT; i++) {
    uint8_t parity_sum = 0;

    for (uint8_t j = 0; j < EM_ROW_COUNT + 1; j++) {
      parity_sum += (*card_data >> (EM_COLUMN_POS - i + j * EM_BITS_PER_ROW_COUNT)) & 1;
    }

    if (parity_sum % 2) {
      return false;
    }
  }

  return true;
}

static void decoder_start(rfid_em4100_state_t *proto) {
  memset(proto->data, 0, EM4100_DECODED_DATA_SIZE);
  proto->encoded_data = 0;
  rfid_manchester_advance(proto->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &proto->decoder_manchester_state,
                          NULL);
}

static bool decoder_feed(rfid_em4100_state_t *proto, bool level, uint32_t duration) {
  bool result = false;

  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;

  if (duration > get_short_time_low(proto) && duration < get_short_time_high(proto)) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (duration > get_long_time_low(proto) && duration < get_long_time_high(proto)) {
    if (!level) {
      event = RFID_MANCHESTER_LONG_HIGH;
    } else {
      event = RFID_MANCHESTER_LONG_LOW;
    }
  }

  if (event != RFID_MANCHESTER_RESET) {
    bool data;
    bool data_ok = rfid_manchester_advance(
        proto->decoder_manchester_state, event, &proto->decoder_manchester_state, &data);

    if (data_ok) {
      bool carry = proto->encoded_epilogue >> 63 & 0b1;

      proto->encoded_data = (proto->encoded_data << 1) | carry;
      proto->encoded_epilogue = (proto->encoded_epilogue << 1) | data;

      if (em4100_can_be_decoded((uint8_t *)&proto->encoded_data,
                                sizeof(rfid_em4100_decoded_data_state_t),
                                (uint8_t *)&proto->encoded_epilogue)) {
        em4100_decode((uint8_t *)&proto->encoded_data,
                      sizeof(rfid_em4100_decoded_data_state_t),
                      proto->data,
                      EM4100_DECODED_DATA_SIZE);
        result = true;
      }
    }
  }

  return result;
}

static void
em4100_write_nibble(bool low_nibble, uint8_t data, rfid_em4100_decoded_data_state_t *encoded_data) {
  uint8_t parity_sum = 0;
  uint8_t start = 0;
  if (!low_nibble)
    start = 4;

  for (int8_t i = (start + 3); i >= start; i--) {
    parity_sum += (data >> i) & 1;
    *encoded_data = (*encoded_data << 1) | ((data >> i) & 1);
  }

  *encoded_data = (*encoded_data << 1) | ((parity_sum % 2) & 1);
}

static bool encoder_start(rfid_em4100_state_t *proto) {
  proto->encoded_data = 0b111111111;

  for (uint8_t i = 0; i < EM4100_DECODED_DATA_SIZE; i++) {
    em4100_write_nibble(false, proto->data[i], &proto->encoded_data);
    em4100_write_nibble(true, proto->data[i], &proto->encoded_data);
  }

  uint8_t parity_sum;

  for (uint8_t c = 0; c < EM_COLUMN_COUNT; c++) {
    parity_sum = 0;
    for (uint8_t i = 1; i <= EM_ROW_COUNT; i++) {
      uint8_t parity_bit = (proto->encoded_data >> (i * EM_BITS_PER_ROW_COUNT - 1)) & 1;
      parity_sum += parity_bit;
    }
    proto->encoded_data = (proto->encoded_data << 1) | ((parity_sum % 2) & 1);
  }

  proto->encoded_data = (proto->encoded_data << 1) | 0;

  proto->encoded_data_index = 0;
  proto->encoded_polarity = true;

  return true;
}

static rfid_symbol_t encoder_yield(rfid_em4100_state_t *proto) {
  bool level = (proto->encoded_data >> (63 - proto->encoded_data_index)) & 1;
  uint32_t duration = proto->clock_per_bit / 2;

  if (proto->encoded_polarity) {
    proto->encoded_polarity = false;
  } else {
    level = !level;

    proto->encoded_polarity = true;
    proto->encoded_data_index++;
    if (proto->encoded_data_index >= 64) {
      proto->encoded_data_index = 0;
    }
  }

  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_em4100_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  em4100_decode((uint8_t *)&protocol->encoded_data,
                sizeof(rfid_em4100_decoded_data_state_t),
                protocol->data,
                EM4100_DECODED_DATA_SIZE);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | get_t5577_bitrate(protocol) |
                               (2 << RFID_T5577_MAXBLOCK_SHIFT));
    request->t5577.block[1] = protocol->encoded_data >> 32;
    request->t5577.block[2] = protocol->encoded_data;
    request->t5577.count = 3;
    result = true;
  } else if (request->target == RFID_PROGRAM_EM4305) {
    request->em4305.word[4] = (RFID_EM4305_MODULATION_MANCHESTER | get_em4305_bitrate(protocol) |
                               (6 << RFID_EM4305_MAXBLOCK_SHIFT));
    uint64_t encoded_data_reversed = 0;
    for (uint8_t i = 0; i < 64; i++) {
      encoded_data_reversed = (encoded_data_reversed << 1) | ((protocol->encoded_data >> i) & 1);
    }
    request->em4305.word[5] = encoded_data_reversed;
    request->em4305.word[6] = encoded_data_reversed >> 32;
    request->em4305.mask = 0x70;
    result = true;
  }
  return result;
}

static void initialize_em4100(void *context) {
  rfid_em4100_state_t *proto = context;
  proto->clock_per_bit = 64;

  ESP_LOGD(TAG, "Initialized protocol state");
}

static void initialize_em4100_32(void *context) {
  rfid_em4100_state_t *proto = context;
  proto->clock_per_bit = 32;

  ESP_LOGD(TAG, "Initialized protocol state");
}

static void initialize_em4100_16(void *context) {
  rfid_em4100_state_t *proto = context;
  proto->clock_per_bit = 16;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_em4100(void *state) {
  decoder_start((rfid_em4100_state_t *)state);
}
static bool feed_em4100(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_em4100_state_t *)state, level, duration);
}
static uint8_t *data_em4100(void *state) {
  return get_data((rfid_em4100_state_t *)state);
}
static bool encode_em4100(void *state) {
  return encoder_start((rfid_em4100_state_t *)state);
}
static rfid_symbol_t next_em4100(void *state) {
  return encoder_yield((rfid_em4100_state_t *)state);
}
static bool program_em4100(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_em4100_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_em4100 = {
    .info = {.name = "EM4100",
             .data_size = EM4100_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = true},
    .state_size = sizeof(rfid_em4100_state_t),
    .initialize = initialize_em4100,
    .reset = reset_em4100,
    .feed = feed_em4100,
    .data = data_em4100,
    .encode = encode_em4100,
    .next = next_em4100,
    .program = program_em4100,
};

static void reset_em4100_32(void *state) {
  decoder_start((rfid_em4100_state_t *)state);
}
static bool feed_em4100_32(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_em4100_state_t *)state, level, duration);
}
static uint8_t *data_em4100_32(void *state) {
  return get_data((rfid_em4100_state_t *)state);
}
static bool encode_em4100_32(void *state) {
  return encoder_start((rfid_em4100_state_t *)state);
}
static rfid_symbol_t next_em4100_32(void *state) {
  return encoder_yield((rfid_em4100_state_t *)state);
}
static bool program_em4100_32(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_em4100_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_em4100_32 = {
    .info = {.name = "EM4100/32",
             .data_size = EM4100_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = true},
    .state_size = sizeof(rfid_em4100_state_t),
    .initialize = initialize_em4100_32,
    .reset = reset_em4100_32,
    .feed = feed_em4100_32,
    .data = data_em4100_32,
    .encode = encode_em4100_32,
    .next = next_em4100_32,
    .program = program_em4100_32,
};

static void reset_em4100_16(void *state) {
  decoder_start((rfid_em4100_state_t *)state);
}
static bool feed_em4100_16(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_em4100_state_t *)state, level, duration);
}
static uint8_t *data_em4100_16(void *state) {
  return get_data((rfid_em4100_state_t *)state);
}
static bool encode_em4100_16(void *state) {
  return encoder_start((rfid_em4100_state_t *)state);
}
static rfid_symbol_t next_em4100_16(void *state) {
  return encoder_yield((rfid_em4100_state_t *)state);
}
static bool program_em4100_16(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_em4100_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_em4100_16 = {
    .info = {.name = "EM4100/16",
             .data_size = EM4100_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = true},
    .state_size = sizeof(rfid_em4100_state_t),
    .initialize = initialize_em4100_16,
    .reset = reset_em4100_16,
    .feed = feed_em4100_16,
    .data = data_em4100_16,
    .encode = encode_em4100_16,
    .next = next_em4100_16,
    .program = program_em4100_16,
};
