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
// Copyright 2024 Leptoptilos <leptoptilos@icloud.com>

#include "rfid_protocol_internal.h"

static const char *TAG = "RFID_ELECTRA";

typedef uint64_t rfid_electra_decoded_data_state_t;

#define EM_HEADER_POS  (55)
#define EM_HEADER_MASK (0x1FFLLU << EM_HEADER_POS)

#define EM_FIRST_ROW_POS (50)

#define EM_ROW_COUNT          (10)
#define EM_COLUMN_COUNT       (4)
#define EM_BITS_PER_ROW_COUNT (EM_COLUMN_COUNT + 1)

#define EM_COLUMN_POS     (4)
#define ELECTRA_STOP_POS  (0)
#define ELECTRA_STOP_MASK (0x1LLU << ELECTRA_STOP_POS)

#define EM_HEADER_AND_STOP_MASK (EM_HEADER_MASK | ELECTRA_STOP_MASK)
#define EM_HEADER_AND_STOP_DATA (EM_HEADER_MASK)

#define ELECTRA_DECODED_BASE_DATA_SIZE (5)
#define ELECTRA_ENCODED_BASE_DATA_SIZE (sizeof(rfid_electra_decoded_data_state_t))

#define ELECTRA_DECODED_EPILOGUE_SIZE (3)
#define ELECTRA_ENCODED_EPILOGUE_SIZE (sizeof(rfid_electra_decoded_data_state_t))

#define ELECTRA_DECODED_DATA_SIZE (ELECTRA_DECODED_BASE_DATA_SIZE + ELECTRA_DECODED_EPILOGUE_SIZE)
#define ELECTRA_ENCODED_DATA_SIZE (ELECTRA_ENCODED_BASE_DATA_SIZE + ELECTRA_ENCODED_EPILOGUE_SIZE)

#define ELECTRA_DECODED_DATA_EPILOGUE_START_POS (ELECTRA_DECODED_BASE_DATA_SIZE)

#define ELECTRA_CLOCK_PER_BIT (64)

#define ELECTRA_READ_SHORT_TIME  (256)
#define ELECTRA_READ_LONG_TIME   (512)
#define ELECTRA_READ_JITTER_TIME (100)

#define ELECTRA_READ_SHORT_TIME_LOW  (ELECTRA_READ_SHORT_TIME - ELECTRA_READ_JITTER_TIME)
#define ELECTRA_READ_SHORT_TIME_HIGH (ELECTRA_READ_SHORT_TIME + ELECTRA_READ_JITTER_TIME)
#define ELECTRA_READ_LONG_TIME_LOW   (ELECTRA_READ_LONG_TIME - ELECTRA_READ_JITTER_TIME)
#define ELECTRA_READ_LONG_TIME_HIGH  (ELECTRA_READ_LONG_TIME + ELECTRA_READ_JITTER_TIME)

#define EM_ENCODED_DATA_HEADER (0xFF80000000000000ULL)

typedef struct {
  uint8_t data[ELECTRA_DECODED_DATA_SIZE];

  rfid_electra_decoded_data_state_t encoded_base_data;
  rfid_electra_decoded_data_state_t encoded_epilogue;

  uint8_t encoded_data_index;
  bool encoded_polarity;

  rfid_manchester_state_t decoder_manchester_state;
} rfid_electra_state_t;

static uint8_t *get_data(rfid_electra_state_t *proto);
static void electra_decode(const uint8_t *encoded_base_data,
                           const uint8_t encoded_base_data_size,
                           const uint8_t *encoded_epilogue,
                           const uint8_t encoded_epilogue_size,
                           uint8_t *decoded_data,
                           const uint8_t decoded_data_size);
static bool electra_can_be_decoded(const uint8_t *encoded_base_data,
                                   const uint8_t encoded_base_data_size,
                                   const uint8_t *encoded_epilogue_data,
                                   const uint8_t encoded_epilogue_data_size);
static void decoder_start(rfid_electra_state_t *proto);
static bool decoder_feed(rfid_electra_state_t *proto, bool level, uint32_t duration);
static void em_write_nibble(bool low_nibble,
                            uint8_t data,
                            rfid_electra_decoded_data_state_t *encoded_base_data);
static bool encoder_start(rfid_electra_state_t *proto);
static rfid_symbol_t encoder_yield(rfid_electra_state_t *proto);
static bool write_data(rfid_electra_state_t *protocol, void *data);
static void initialize_electra(void *context);

static uint8_t *get_data(rfid_electra_state_t *proto) {
  return proto->data;
}

static void electra_decode(const uint8_t *encoded_base_data,
                           const uint8_t encoded_base_data_size,
                           const uint8_t *encoded_epilogue,
                           const uint8_t encoded_epilogue_size,
                           uint8_t *decoded_data,
                           const uint8_t decoded_data_size) {
  assert(decoded_data_size >= ELECTRA_DECODED_DATA_SIZE);
  assert(encoded_base_data_size >= ELECTRA_ENCODED_BASE_DATA_SIZE);
  assert(encoded_epilogue_size >= ELECTRA_ENCODED_EPILOGUE_SIZE);

  uint8_t decoded_data_index = 0;
  rfid_electra_decoded_data_state_t base_data =
      *((rfid_electra_decoded_data_state_t *)(encoded_base_data));

  memset(decoded_data, 0, decoded_data_size);

  for (uint8_t i = 0; i < 9; i++) {
    base_data = base_data << 1;
  }

  uint8_t value = 0;
  for (uint8_t r = 0; r < EM_ROW_COUNT; r++) {
    uint8_t nibble = 0;
    for (uint8_t i = 0; i < 5; i++) {
      if (i < 4)
        nibble = (nibble << 1) | (base_data & (1LLU << 63) ? 1 : 0);
      base_data = base_data << 1;
    }
    value = (value << 4) | nibble;
    if (r % 2) {
      decoded_data[decoded_data_index] |= value;
      decoded_data_index++;
      value = 0;
    }
  }

  decoded_data[ELECTRA_DECODED_DATA_EPILOGUE_START_POS] =
      encoded_epilogue[ELECTRA_ENCODED_EPILOGUE_SIZE - 1];
  decoded_data[ELECTRA_DECODED_DATA_EPILOGUE_START_POS + 1] =
      encoded_epilogue[ELECTRA_ENCODED_EPILOGUE_SIZE - 2];
  decoded_data[ELECTRA_DECODED_DATA_EPILOGUE_START_POS + 2] =
      encoded_epilogue[ELECTRA_ENCODED_EPILOGUE_SIZE - 3];
}

static bool electra_can_be_decoded(const uint8_t *encoded_base_data,
                                   const uint8_t encoded_base_data_size,
                                   const uint8_t *encoded_epilogue_data,
                                   const uint8_t encoded_epilogue_data_size) {
  assert(encoded_base_data_size >= ELECTRA_ENCODED_BASE_DATA_SIZE);
  assert(encoded_epilogue_data_size >= ELECTRA_ENCODED_EPILOGUE_SIZE);
  const rfid_electra_decoded_data_state_t *base_data =
      (rfid_electra_decoded_data_state_t *)encoded_base_data;
  const rfid_electra_decoded_data_state_t *epilogue =
      (rfid_electra_decoded_data_state_t *)encoded_epilogue_data;

  if ((*epilogue & EM_ENCODED_DATA_HEADER) == EM_ENCODED_DATA_HEADER)
    return false;

  if ((*base_data & EM_HEADER_AND_STOP_MASK) != EM_HEADER_AND_STOP_DATA)
    return false;

  for (uint8_t i = 0; i < EM_ROW_COUNT; i++) {
    uint8_t parity_sum = 0;

    for (uint8_t j = 0; j < EM_BITS_PER_ROW_COUNT; j++) {
      parity_sum += (*base_data >> (EM_FIRST_ROW_POS - i * EM_BITS_PER_ROW_COUNT + j)) & 1;
    }

    if (parity_sum % 2) {
      return false;
    }
  }

  for (uint8_t i = 0; i < EM_COLUMN_COUNT; i++) {
    uint8_t parity_sum = 0;

    for (uint8_t j = 0; j < EM_ROW_COUNT + 1; j++) {
      parity_sum += (*base_data >> (EM_COLUMN_POS - i + j * EM_BITS_PER_ROW_COUNT)) & 1;
    }

    if (parity_sum % 2) {
      ESP_LOGD(TAG,
               "Unexpected column parity found. EM4100 data: %016llX",
               rfid_bits_bytes_to_num_be(encoded_base_data, encoded_base_data_size));
      return false;
    }
  }

  uint8_t epilogue_filler = encoded_epilogue_data[(ELECTRA_ENCODED_EPILOGUE_SIZE - 1) - 2];

  for (uint8_t i = 0; i < ((ELECTRA_ENCODED_EPILOGUE_SIZE - 1) - 2); i++)
    if (encoded_epilogue_data[i] != epilogue_filler) {
      ESP_LOGD(TAG, "Unexpected epilogue filler found: %016llX", *epilogue);
      return false;
    }

  return true;
}

static void decoder_start(rfid_electra_state_t *proto) {
  memset(proto->data, 0, ELECTRA_DECODED_DATA_SIZE);
  proto->encoded_base_data = 0;
  proto->encoded_epilogue = 0;

  rfid_manchester_advance(proto->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &proto->decoder_manchester_state,
                          NULL);
}

static bool decoder_feed(rfid_electra_state_t *proto, bool level, uint32_t duration) {
  bool result = false;

  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;

  if (duration > ELECTRA_READ_SHORT_TIME_LOW && duration < ELECTRA_READ_SHORT_TIME_HIGH) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (duration > ELECTRA_READ_LONG_TIME_LOW && duration < ELECTRA_READ_LONG_TIME_HIGH) {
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

      proto->encoded_base_data = (proto->encoded_base_data << 1) | carry;
      proto->encoded_epilogue = (proto->encoded_epilogue << 1) | data;

      if (electra_can_be_decoded((uint8_t *)&proto->encoded_base_data,
                                 ELECTRA_ENCODED_BASE_DATA_SIZE,
                                 (uint8_t *)&proto->encoded_epilogue,
                                 ELECTRA_ENCODED_EPILOGUE_SIZE)) {
        electra_decode((uint8_t *)&proto->encoded_base_data,
                       ELECTRA_ENCODED_BASE_DATA_SIZE,
                       (uint8_t *)&proto->encoded_epilogue,
                       ELECTRA_ENCODED_EPILOGUE_SIZE,
                       proto->data,
                       ELECTRA_DECODED_DATA_SIZE);
        result = true;
      }
    }
  }

  return result;
}

static void em_write_nibble(bool low_nibble,
                            uint8_t data,
                            rfid_electra_decoded_data_state_t *encoded_base_data) {
  uint8_t parity_sum = 0;
  uint8_t start = 0;
  if (!low_nibble)
    start = 4;

  for (int8_t i = (start + 3); i >= start; i--) {
    parity_sum += (data >> i) & 1;
    *encoded_base_data = (*encoded_base_data << 1) | ((data >> i) & 1);
  }

  *encoded_base_data = (*encoded_base_data << 1) | ((parity_sum % 2) & 1);
}

static bool encoder_start(rfid_electra_state_t *proto) {
  proto->encoded_base_data = 0b111111111;

  for (uint8_t i = 0; i < ELECTRA_DECODED_BASE_DATA_SIZE; i++) {
    em_write_nibble(false, proto->data[i], &proto->encoded_base_data);
    em_write_nibble(true, proto->data[i], &proto->encoded_base_data);
  }

  uint8_t parity_sum;

  for (uint8_t c = 0; c < EM_COLUMN_COUNT; c++) {
    parity_sum = 0;
    for (uint8_t i = 1; i <= EM_ROW_COUNT; i++) {
      uint8_t parity_bit = (proto->encoded_base_data >> (i * EM_BITS_PER_ROW_COUNT - 1)) & 1;
      parity_sum += parity_bit;
    }
    proto->encoded_base_data = (proto->encoded_base_data << 1) | ((parity_sum % 2) & 1);
  }

  proto->encoded_base_data = (proto->encoded_base_data << 1) | 0;

  proto->encoded_data_index = 0;
  proto->encoded_polarity = true;

  proto->encoded_epilogue = (proto->data[ELECTRA_DECODED_DATA_EPILOGUE_START_POS]);
  proto->encoded_epilogue <<= 8;
  proto->encoded_epilogue |= (proto->data[ELECTRA_DECODED_DATA_EPILOGUE_START_POS + 1]);

  for (uint8_t i = 2; i < ELECTRA_ENCODED_EPILOGUE_SIZE; i++) {
    proto->encoded_epilogue <<= 8;
    proto->encoded_epilogue |= proto->data[ELECTRA_DECODED_DATA_EPILOGUE_START_POS + 2];
  }

  return true;
}

static rfid_symbol_t encoder_yield(rfid_electra_state_t *proto) {
  bool level;
  if (proto->encoded_data_index < 64)
    level = (proto->encoded_base_data >> (63 - proto->encoded_data_index)) & 1;
  else
    level = (proto->encoded_epilogue >> (63 - (proto->encoded_data_index - 64))) & 1;

  uint32_t duration = ELECTRA_CLOCK_PER_BIT / 2;

  if (proto->encoded_polarity) {
    proto->encoded_polarity = false;
  } else {
    level = !level;

    proto->encoded_polarity = true;
    proto->encoded_data_index++;
    if (proto->encoded_data_index >= 128) {
      proto->encoded_data_index = 0;
    }
  }

  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_electra_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  electra_decode((uint8_t *)&protocol->encoded_base_data,
                 sizeof(rfid_electra_decoded_data_state_t),
                 (uint8_t *)&protocol->encoded_epilogue,
                 sizeof(rfid_electra_decoded_data_state_t),
                 protocol->data,
                 ELECTRA_DECODED_DATA_SIZE);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_64 |
                               (4 << RFID_T5577_MAXBLOCK_SHIFT));
    request->t5577.block[1] = protocol->encoded_base_data >> 32;
    request->t5577.block[2] = protocol->encoded_base_data & 0xFFFFFFFF;
    request->t5577.block[3] = protocol->encoded_epilogue >> 32;
    request->t5577.block[4] = protocol->encoded_epilogue & 0xFFFFFFFF;
    request->t5577.count = 5;
    result = true;
  } else if (request->target == RFID_PROGRAM_EM4305) {
    request->em4305.word[4] = (RFID_EM4305_MODULATION_MANCHESTER | RFID_EM4305_SET_BITRATE(64) |
                               (8 << RFID_EM4305_MAXBLOCK_SHIFT));
    uint64_t encoded_data_reversed = 0;
    uint64_t encoded_epilogue_reversed = 0;
    for (uint8_t i = 0; i < 64; i++) {
      encoded_data_reversed =
          (encoded_data_reversed << 1) | ((protocol->encoded_base_data >> i) & 1);
      encoded_epilogue_reversed =
          (encoded_epilogue_reversed << 1) | ((protocol->encoded_epilogue >> i) & 1);
    }
    request->em4305.word[5] = encoded_data_reversed & 0xFFFFFFFF;
    request->em4305.word[6] = encoded_data_reversed >> 32;
    request->em4305.word[7] = encoded_epilogue_reversed & 0xFFFFFFFF;
    request->em4305.word[8] = encoded_epilogue_reversed >> 32;
    request->em4305.mask = 0x01F0;
    result = true;
  }
  return result;
}

static void initialize_electra(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_electra(void *state) {
  decoder_start((rfid_electra_state_t *)state);
}
static bool feed_electra(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_electra_state_t *)state, level, duration);
}
static uint8_t *data_electra(void *state) {
  return get_data((rfid_electra_state_t *)state);
}
static bool encode_electra(void *state) {
  return encoder_start((rfid_electra_state_t *)state);
}
static rfid_symbol_t next_electra(void *state) {
  return encoder_yield((rfid_electra_state_t *)state);
}
static bool program_electra(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_electra_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_electra = {
    .info = {.name = "Electra",
             .data_size = ELECTRA_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = true},
    .state_size = sizeof(rfid_electra_state_t),
    .initialize = initialize_electra,
    .reset = reset_electra,
    .feed = feed_electra,
    .data = data_electra,
    .encode = encode_electra,
    .next = next_electra,
    .program = program_electra,
};
