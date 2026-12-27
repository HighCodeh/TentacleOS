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

static const uint8_t s_preamble[] = {0xA0, 0x00, 0x00, 0x00};

static const char *TAG = "RFID_INDALA26";

#define INDALA26_PREAMBLE_BIT_SIZE  (33)
#define INDALA26_PREAMBLE_DATA_SIZE (5)

#define INDALA26_ENCODED_BIT_SIZE  (64)
#define INDALA26_ENCODED_DATA_SIZE (((INDALA26_ENCODED_BIT_SIZE) / 8) + INDALA26_PREAMBLE_DATA_SIZE)
#define INDALA26_ENCODED_DATA_LAST ((INDALA26_ENCODED_BIT_SIZE) / 8)

#define INDALA26_DECODED_BIT_SIZE  (28)
#define INDALA26_DECODED_DATA_SIZE (4)

#define INDALA26_US_PER_BIT             (255)
#define INDALA26_ENCODER_PULSES_PER_BIT (16)

typedef struct {
  uint8_t data_index;
  uint8_t bit_clock_index;
  bool last_bit;
  bool current_polarity;
  bool pulse_phase;
} rfid_indala_encoder_state_t;

typedef struct {
  uint8_t encoded_data[INDALA26_ENCODED_DATA_SIZE];
  uint8_t negative_encoded_data[INDALA26_ENCODED_DATA_SIZE];
  uint8_t corrupted_encoded_data[INDALA26_ENCODED_DATA_SIZE];
  uint8_t corrupted_negative_encoded_data[INDALA26_ENCODED_DATA_SIZE];

  uint8_t data[INDALA26_DECODED_DATA_SIZE];
  rfid_indala_encoder_state_t encoder;
} rfid_indala_state_t;

static uint8_t *get_data(rfid_indala_state_t *protocol);
static void decoder_start(rfid_indala_state_t *protocol);
static bool check_preamble(uint8_t *data, size_t bit_index);
static bool can_be_decoded(uint8_t *data);
static bool decoder_feed_internal(bool polarity, uint32_t time, uint8_t *data);
static void decoder_save(uint8_t *data_to, const uint8_t *data_from);
static bool decoder_feed(rfid_indala_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_indala_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_indala_state_t *protocol);
static bool write_data(rfid_indala_state_t *protocol, void *data);
static void initialize_indala26(void *context);

static uint8_t *get_data(rfid_indala_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_indala_state_t *protocol) {
  memset(protocol->encoded_data, 0, INDALA26_ENCODED_DATA_SIZE);
  memset(protocol->negative_encoded_data, 0, INDALA26_ENCODED_DATA_SIZE);
  memset(protocol->corrupted_encoded_data, 0, INDALA26_ENCODED_DATA_SIZE);
  memset(protocol->corrupted_negative_encoded_data, 0, INDALA26_ENCODED_DATA_SIZE);
}

static bool check_preamble(uint8_t *data, size_t bit_index) {
  if (memcmp(data + bit_index / 8, s_preamble, sizeof(s_preamble)) != 0)
    return false;
  if (rfid_bits_get_bit(data, bit_index + 32) != 1)
    return false;
  return true;
}

static bool can_be_decoded(uint8_t *data) {
  if (!check_preamble(data, 0))
    return false;
  if (!check_preamble(data, 64))
    return false;
  if (rfid_bits_get_bit(data, 61) != 0)
    return false;
  if (rfid_bits_get_bit(data, 60) != 0)
    return false;
  return true;
}

static bool decoder_feed_internal(bool polarity, uint32_t time, uint8_t *data) {
  time += (INDALA26_US_PER_BIT / 2);

  size_t bit_count = (time / INDALA26_US_PER_BIT);
  bool result = false;

  if (bit_count < INDALA26_ENCODED_BIT_SIZE) {
    for (size_t i = 0; i < bit_count; i++) {
      rfid_bits_push_bit(data, INDALA26_ENCODED_DATA_SIZE, polarity);
      if (can_be_decoded(data)) {
        result = true;
        break;
      }
    }
  }

  return result;
}

static void decoder_save(uint8_t *data_to, const uint8_t *data_from) {
  rfid_bits_copy(data_to, 0, data_from, (rfid_bits_span_t){33, 22});
  rfid_bits_copy(data_to, 22, data_from, (rfid_bits_span_t){55, 5});
  rfid_bits_copy(data_to, 27, data_from, (rfid_bits_span_t){62, 2});
}

static bool decoder_feed(rfid_indala_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  if (duration > (INDALA26_US_PER_BIT / 2)) {
    if (decoder_feed_internal(level, duration, protocol->encoded_data)) {
      decoder_save(protocol->data, protocol->encoded_data);
      ESP_LOGD(TAG, "Positive");
      result = true;
      return result;
    }

    if (decoder_feed_internal(!level, duration, protocol->negative_encoded_data)) {
      decoder_save(protocol->data, protocol->negative_encoded_data);
      ESP_LOGD(TAG, "Negative");
      result = true;
      return result;
    }
  }

  if (duration > (INDALA26_US_PER_BIT / 4)) {
    if (level) {
      duration += 120;
    } else {
      if (duration > 120) {
        duration -= 120;
      }
    }

    if (decoder_feed_internal(level, duration, protocol->corrupted_encoded_data)) {
      decoder_save(protocol->data, protocol->corrupted_encoded_data);
      ESP_LOGD(TAG, "Positive Corrupted");

      result = true;
      return result;
    }

    if (decoder_feed_internal(!level, duration, protocol->corrupted_negative_encoded_data)) {
      decoder_save(protocol->data, protocol->corrupted_negative_encoded_data);
      ESP_LOGD(TAG, "Negative Corrupted");

      result = true;
      return result;
    }
  }

  return result;
}

static bool encoder_start(rfid_indala_state_t *protocol) {
  memset(protocol->encoded_data, 0, INDALA26_ENCODED_DATA_SIZE);
  memcpy(protocol->encoded_data, s_preamble, sizeof(s_preamble));
  rfid_bits_set_bit(protocol->encoded_data, 32, 1);
  rfid_bits_copy(protocol->encoded_data, 33, protocol->data, (rfid_bits_span_t){0, 22});
  rfid_bits_copy(protocol->encoded_data, 55, protocol->data, (rfid_bits_span_t){22, 5});
  rfid_bits_copy(protocol->encoded_data, 62, protocol->data, (rfid_bits_span_t){27, 2});

  protocol->encoder.last_bit =
      rfid_bits_get_bit(protocol->encoded_data, INDALA26_ENCODED_BIT_SIZE - 1);
  protocol->encoder.data_index = 0;
  protocol->encoder.current_polarity = true;
  protocol->encoder.pulse_phase = true;
  protocol->encoder.bit_clock_index = 0;

  return true;
}

static rfid_symbol_t encoder_yield(rfid_indala_state_t *protocol) {
  rfid_symbol_t level_duration;
  rfid_indala_encoder_state_t *encoder = &protocol->encoder;

  if (encoder->pulse_phase) {
    level_duration = rfid_symbol_make(encoder->current_polarity, 1);
    encoder->pulse_phase = false;
  } else {
    level_duration = rfid_symbol_make(!encoder->current_polarity, 1);
    encoder->pulse_phase = true;

    encoder->bit_clock_index++;
    if (encoder->bit_clock_index >= INDALA26_ENCODER_PULSES_PER_BIT) {
      encoder->bit_clock_index = 0;

      bool current_bit = rfid_bits_get_bit(protocol->encoded_data, encoder->data_index);

      if (current_bit != encoder->last_bit) {
        encoder->current_polarity = !encoder->current_polarity;
      }

      encoder->last_bit = current_bit;

      rfid_bits_increment_index(encoder->data_index, INDALA26_ENCODED_BIT_SIZE);
    }
  }

  return level_duration;
}

static bool write_data(rfid_indala_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] =
        RFID_T5577_BITRATE_RF_32 | RFID_T5577_MODULATION_PSK1 | (2 << RFID_T5577_MAXBLOCK_SHIFT);
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.count = 3;
    result = true;
  }
  return result;
}

static void initialize_indala26(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_indala26(void *state) {
  decoder_start((rfid_indala_state_t *)state);
}
static bool feed_indala26(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_indala_state_t *)state, level, duration);
}
static uint8_t *data_indala26(void *state) {
  return get_data((rfid_indala_state_t *)state);
}
static bool encode_indala26(void *state) {
  return encoder_start((rfid_indala_state_t *)state);
}
static rfid_symbol_t next_indala26(void *state) {
  return encoder_yield((rfid_indala_state_t *)state);
}
static bool program_indala26(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_indala_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_indala26 = {
    .info = {.name = "Indala26",
             .data_size = INDALA26_DECODED_DATA_SIZE,
             .confirmations = 6,
             .has_ask = false,
             .has_psk = true},
    .state_size = sizeof(rfid_indala_state_t),
    .initialize = initialize_indala26,
    .reset = reset_indala26,
    .feed = feed_indala26,
    .data = data_indala26,
    .encode = encode_indala26,
    .next = next_indala26,
    .program = program_indala26,
};
