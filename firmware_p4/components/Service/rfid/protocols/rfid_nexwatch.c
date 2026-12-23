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

static const uint8_t s_preamble[] = {0x56, 0x00, 0x00, 0x00};

static const char *TAG = "RFID_NEXWATCH";

#define NEXWATCH_PREAMBLE_BIT_SIZE  (8)
#define NEXWATCH_PREAMBLE_DATA_SIZE (1)

#define NEXWATCH_ENCODED_BIT_SIZE  (96)
#define NEXWATCH_ENCODED_DATA_SIZE ((NEXWATCH_ENCODED_BIT_SIZE) / 8)

#define NEXWATCH_DECODED_BIT_SIZE  (NEXWATCH_DECODED_DATA_SIZE * 8)
#define NEXWATCH_DECODED_DATA_SIZE (8)
#define PARITY_BYTES               5U
#define PARITY_MASK                0x0FU
#define ENCODED_PAYLOAD_BYTE       5U

#define NEXWATCH_US_PER_BIT             (255)
#define NEXWATCH_ENCODER_PULSES_PER_BIT (16)

typedef struct {
  uint8_t data_index;
  uint8_t bit_clock_index;
  bool last_bit;
  bool current_polarity;
  bool pulse_phase;
} rfid_nexwatch_encoder_state_t;

typedef struct {
  uint8_t encoded_data[NEXWATCH_ENCODED_DATA_SIZE];
  uint8_t negative_encoded_data[NEXWATCH_ENCODED_DATA_SIZE];
  uint8_t corrupted_encoded_data[NEXWATCH_ENCODED_DATA_SIZE];
  uint8_t corrupted_negative_encoded_data[NEXWATCH_ENCODED_DATA_SIZE];

  uint8_t data[NEXWATCH_DECODED_DATA_SIZE];
  rfid_nexwatch_encoder_state_t encoder;
} rfid_nexwatch_state_t;

static uint8_t *get_data(rfid_nexwatch_state_t *protocol);
static void decoder_start(rfid_nexwatch_state_t *protocol);
static bool check_preamble(uint8_t *data, size_t bit_index);
static uint8_t parity_swap(uint8_t parity);
static uint8_t compute_parity(const uint8_t hexid[5]);
static bool can_be_decoded(uint8_t *data);
static bool decoder_feed_internal(bool polarity, uint32_t time, uint8_t *data);
static void decoder_save(uint8_t *data_to, const uint8_t *data_from);
static bool decoder_feed(rfid_nexwatch_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_nexwatch_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_nexwatch_state_t *protocol);
static bool write_data(rfid_nexwatch_state_t *protocol, void *data);
static void initialize_nexwatch(void *context);

bool rfid_nexwatch_has_parity(const uint8_t *payload) {
  if (!payload)
    return false;
  uint8_t bytes[PARITY_BYTES];
  memcpy(bytes, payload, sizeof(bytes));
  uint8_t expected = bytes[PARITY_BYTES - 1U] & PARITY_MASK;
  bytes[PARITY_BYTES - 1U] &= (uint8_t)~PARITY_MASK;
  return compute_parity(bytes) == expected;
}

static uint8_t *get_data(rfid_nexwatch_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_nexwatch_state_t *protocol) {
  memset(protocol->encoded_data, 0, NEXWATCH_ENCODED_DATA_SIZE);
  memset(protocol->negative_encoded_data, 0, NEXWATCH_ENCODED_DATA_SIZE);
  memset(protocol->corrupted_encoded_data, 0, NEXWATCH_ENCODED_DATA_SIZE);
  memset(protocol->corrupted_negative_encoded_data, 0, NEXWATCH_ENCODED_DATA_SIZE);
}

static bool check_preamble(uint8_t *data, size_t bit_index) {
  if (rfid_bits_get_bits(data, bit_index, 8) != 0b01010110)
    return false;
  return true;
}

static uint8_t parity_swap(uint8_t parity) {
  uint8_t a = ((parity >> 3) & 1);
  a |= (((parity >> 1) & 1) << 1);
  a |= (((parity >> 2) & 1) << 2);
  a |= ((parity & 1) << 3);
  return a;
}

static uint8_t compute_parity(const uint8_t hexid[5]) {
  uint8_t p = 0;
  for (uint8_t i = 0; i < 5; i++) {
    p ^= ((hexid[i]) & 0xF0) >> 4;
    p ^= ((hexid[i]) & 0x0F);
  }
  return parity_swap(p);
}

static bool can_be_decoded(uint8_t *data) {
  if (!check_preamble(data, 0))
    return false;

  if (rfid_bits_get_bits_32(data, 8, 32) != 0) {
    return false;
  }

  return rfid_nexwatch_has_parity(data + ENCODED_PAYLOAD_BYTE);
}

static bool decoder_feed_internal(bool polarity, uint32_t time, uint8_t *data) {
  time += (NEXWATCH_US_PER_BIT / 2);

  size_t bit_count = (time / NEXWATCH_US_PER_BIT);
  bool result = false;

  if (bit_count < NEXWATCH_ENCODED_BIT_SIZE) {
    for (size_t i = 0; i < bit_count; i++) {
      rfid_bits_push_bit(data, NEXWATCH_ENCODED_DATA_SIZE, polarity);
      if (can_be_decoded(data)) {
        result = true;
        break;
      }
    }
  }

  return result;
}

static void decoder_save(uint8_t *data_to, const uint8_t *data_from) {
  uint32_t id = rfid_bits_get_bits_32(data_from, 40, 32);
  data_to[4] = (uint8_t)id;
  data_to[3] = (uint8_t)(id >>= 8);
  data_to[2] = (uint8_t)(id >>= 8);
  data_to[1] = (uint8_t)(id >>= 8);
  data_to[0] = (uint8_t)(id >>= 8);
  uint32_t check = rfid_bits_get_bits_32(data_from, 72, 24);
  data_to[7] = (uint8_t)check;
  data_to[6] = (uint8_t)(check >>= 8);
  data_to[5] = (uint8_t)(check >>= 8);
}

static bool decoder_feed(rfid_nexwatch_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  if (duration > (NEXWATCH_US_PER_BIT / 2)) {
    if (decoder_feed_internal(level, duration, protocol->encoded_data)) {
      decoder_save(protocol->data, protocol->encoded_data);
      result = true;
      return result;
    }

    if (decoder_feed_internal(!level, duration, protocol->negative_encoded_data)) {
      decoder_save(protocol->data, protocol->negative_encoded_data);
      result = true;
      return result;
    }
  }

  if (duration > (NEXWATCH_US_PER_BIT / 4)) {
    if (level) {
      duration += 120;
    } else {
      if (duration > 120) {
        duration -= 120;
      }
    }

    if (decoder_feed_internal(level, duration, protocol->corrupted_encoded_data)) {
      decoder_save(protocol->data, protocol->corrupted_encoded_data);

      result = true;
      return result;
    }

    if (decoder_feed_internal(!level, duration, protocol->corrupted_negative_encoded_data)) {
      decoder_save(protocol->data, protocol->corrupted_negative_encoded_data);

      result = true;
      return result;
    }
  }

  return result;
}

static bool encoder_start(rfid_nexwatch_state_t *protocol) {
  memset(protocol->encoded_data, 0, NEXWATCH_ENCODED_DATA_SIZE);
  memcpy(protocol->encoded_data, s_preamble, sizeof(s_preamble));
  rfid_bits_copy(protocol->encoded_data, 32, protocol->data, (rfid_bits_span_t){0, 32});
  rfid_bits_copy(protocol->encoded_data, 64, protocol->data, (rfid_bits_span_t){32, 32});

  protocol->encoder.last_bit =
      rfid_bits_get_bit(protocol->encoded_data, NEXWATCH_ENCODED_BIT_SIZE - 1);
  protocol->encoder.data_index = 0;
  protocol->encoder.current_polarity = true;
  protocol->encoder.pulse_phase = true;
  protocol->encoder.bit_clock_index = 0;

  return true;
}

static rfid_symbol_t encoder_yield(rfid_nexwatch_state_t *protocol) {
  rfid_symbol_t level_duration;
  rfid_nexwatch_encoder_state_t *encoder = &protocol->encoder;

  if (encoder->pulse_phase) {
    level_duration = rfid_symbol_make(encoder->current_polarity, 1);
    encoder->pulse_phase = false;
  } else {
    level_duration = rfid_symbol_make(!encoder->current_polarity, 1);
    encoder->pulse_phase = true;

    encoder->bit_clock_index++;
    if (encoder->bit_clock_index >= NEXWATCH_ENCODER_PULSES_PER_BIT) {
      encoder->bit_clock_index = 0;

      bool current_bit = rfid_bits_get_bit(protocol->encoded_data, encoder->data_index);

      if (current_bit != encoder->last_bit) {
        encoder->current_polarity = !encoder->current_polarity;
      }

      encoder->last_bit = current_bit;

      rfid_bits_increment_index(encoder->data_index, NEXWATCH_ENCODED_BIT_SIZE);
    }
  }

  return level_duration;
}

static bool write_data(rfid_nexwatch_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_MODULATION_PSK1 | RFID_T5577_BITRATE_RF_32 | (3 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.count = 4;
    result = true;
  }
  return result;
}

static void initialize_nexwatch(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_nexwatch(void *state) {
  decoder_start((rfid_nexwatch_state_t *)state);
}
static bool feed_nexwatch(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_nexwatch_state_t *)state, level, duration);
}
static uint8_t *data_nexwatch(void *state) {
  return get_data((rfid_nexwatch_state_t *)state);
}
static bool encode_nexwatch(void *state) {
  return encoder_start((rfid_nexwatch_state_t *)state);
}
static rfid_symbol_t next_nexwatch(void *state) {
  return encoder_yield((rfid_nexwatch_state_t *)state);
}
static bool program_nexwatch(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_nexwatch_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_nexwatch = {
    .info = {.name = "Nexwatch",
             .data_size = NEXWATCH_DECODED_DATA_SIZE,
             .confirmations = 6,
             .has_ask = false,
             .has_psk = true},
    .state_size = sizeof(rfid_nexwatch_state_t),
    .initialize = initialize_nexwatch,
    .reset = reset_nexwatch,
    .feed = feed_nexwatch,
    .data = data_nexwatch,
    .encode = encode_nexwatch,
    .next = next_nexwatch,
    .program = program_nexwatch,
};
