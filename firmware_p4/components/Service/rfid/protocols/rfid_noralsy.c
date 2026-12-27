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

static const char *TAG = "RFID_NORALSY";

#define NORALSY_CLOCK_PER_BIT (32)
#define HEADER_BITS           12U
#define HEADER_VALUE          0xBB0U
#define BODY_BITS             40U
#define BODY_CHECK_BIT        72U
#define FRAME_CHECK_BIT       76U
#define CHECK_BITS            4U

#define NORALSY_ENCODED_BIT_SIZE       (96)
#define NORALSY_ENCODED_BYTE_SIZE      ((NORALSY_ENCODED_BIT_SIZE) / 8)
#define NORALSY_PREAMBLE_BIT_SIZE      (32)
#define NORALSY_PREAMBLE_BYTE_SIZE     ((NORALSY_PREAMBLE_BIT_SIZE) / 8)
#define NORALSY_ENCODED_BYTE_FULL_SIZE ((NORALSY_ENCODED_BIT_SIZE) / 8)
#define NORALSY_DECODED_DATA_SIZE      ((NORALSY_ENCODED_BIT_SIZE) / 8)

#define NORALSY_READ_SHORT_TIME  (128)
#define NORALSY_READ_LONG_TIME   (256)
#define NORALSY_READ_JITTER_TIME (60)

#define NORALSY_READ_SHORT_TIME_LOW  (NORALSY_READ_SHORT_TIME - NORALSY_READ_JITTER_TIME)
#define NORALSY_READ_SHORT_TIME_HIGH (NORALSY_READ_SHORT_TIME + NORALSY_READ_JITTER_TIME)
#define NORALSY_READ_LONG_TIME_LOW   (NORALSY_READ_LONG_TIME - NORALSY_READ_JITTER_TIME)
#define NORALSY_READ_LONG_TIME_HIGH  (NORALSY_READ_LONG_TIME + NORALSY_READ_JITTER_TIME)

typedef struct {
  uint8_t data[NORALSY_ENCODED_BYTE_SIZE];
  uint8_t encoded_data[NORALSY_ENCODED_BYTE_SIZE];

  uint8_t encoded_data_index;
  bool encoded_polarity;

  rfid_manchester_state_t decoder_manchester_state;
} rfid_noralsy_state_t;

static uint8_t checksum(const uint8_t *bits, uint8_t len);
static uint8_t *get_data(rfid_noralsy_state_t *protocol);
static void decode(rfid_noralsy_state_t *protocol);
static bool can_be_decoded(rfid_noralsy_state_t *protocol);
static void decoder_start(rfid_noralsy_state_t *protocol);
static bool decoder_feed(rfid_noralsy_state_t *protocol, bool level, uint32_t duration);
static bool encoder_start(rfid_noralsy_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_noralsy_state_t *protocol);
static bool write_data(rfid_noralsy_state_t *protocol, void *data);
static void initialize_noralsy(void *context);

rfid_noralsy_checks_t rfid_noralsy_check(const uint8_t *data) {
  if (data == NULL)
    return (rfid_noralsy_checks_t){0};
  return (rfid_noralsy_checks_t){
      .has_header = rfid_bits_get_bits_16(data, 0, HEADER_BITS) == HEADER_VALUE,
      .has_body_checksum = checksum(data + NORALSY_PREAMBLE_BYTE_SIZE, BODY_BITS) ==
                           rfid_bits_get_bits(data, BODY_CHECK_BIT, CHECK_BITS),
      .has_frame_checksum =
          checksum(data, FRAME_CHECK_BIT) == rfid_bits_get_bits(data, FRAME_CHECK_BIT, CHECK_BITS),
  };
}

static uint8_t checksum(const uint8_t *bits, uint8_t len) {
  uint8_t sum = 0;
  for (uint8_t i = 0; i < len; i += CHECK_BITS)
    sum ^= rfid_bits_get_bits(bits, i, CHECK_BITS);
  return sum;
}

static uint8_t *get_data(rfid_noralsy_state_t *protocol) {
  return protocol->data;
}

static void decode(rfid_noralsy_state_t *protocol) {
  rfid_bits_copy(
      protocol->data, 0, protocol->encoded_data, (rfid_bits_span_t){0, NORALSY_ENCODED_BIT_SIZE});
}

static bool can_be_decoded(rfid_noralsy_state_t *protocol) {
  if (rfid_bits_get_bits_16(protocol->encoded_data, 0, HEADER_BITS) != HEADER_VALUE)
    return false;
  rfid_noralsy_checks_t checks = rfid_noralsy_check(protocol->encoded_data);
  return checks.has_header && checks.has_body_checksum && checks.has_frame_checksum;
}

static void decoder_start(rfid_noralsy_state_t *protocol) {
  memset(protocol->encoded_data, 0, NORALSY_ENCODED_BYTE_FULL_SIZE);
  rfid_manchester_advance(protocol->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &protocol->decoder_manchester_state,
                          NULL);
}

static bool decoder_feed(rfid_noralsy_state_t *protocol, bool level, uint32_t duration) {
  bool result = false;

  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;

  if (duration > NORALSY_READ_SHORT_TIME_LOW && duration < NORALSY_READ_SHORT_TIME_HIGH) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (duration > NORALSY_READ_LONG_TIME_LOW && duration < NORALSY_READ_LONG_TIME_HIGH) {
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
      rfid_bits_push_bit(protocol->encoded_data, NORALSY_ENCODED_BYTE_FULL_SIZE, data);

      if (can_be_decoded(protocol)) {
        decode(protocol);
        result = true;
      }
    }
  }

  return result;
}

static bool encoder_start(rfid_noralsy_state_t *protocol) {
  rfid_bits_copy(
      protocol->encoded_data, 0, protocol->data, (rfid_bits_span_t){0, NORALSY_ENCODED_BIT_SIZE});

  return true;
}

static rfid_symbol_t encoder_yield(rfid_noralsy_state_t *protocol) {
  bool level = rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_data_index);
  uint32_t duration = NORALSY_CLOCK_PER_BIT / 2;

  if (protocol->encoded_polarity) {
    protocol->encoded_polarity = false;
  } else {
    level = !level;

    protocol->encoded_polarity = true;
    rfid_bits_increment_index(protocol->encoded_data_index, NORALSY_ENCODED_BIT_SIZE);
  }

  return rfid_symbol_make(level, duration);
}

static bool write_data(rfid_noralsy_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);
  decode(protocol);

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_32 |
                               (3 << RFID_T5577_MAXBLOCK_SHIFT) | RFID_T5577_ST_TERMINATOR);

    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);
    request->t5577.block[3] = rfid_bits_get_bits_32(protocol->encoded_data, 64, 32);
    request->t5577.count = 4;
    result = true;
  }
  return result;
}

static void initialize_noralsy(void *context) {
  (void)context;

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_noralsy(void *state) {
  decoder_start((rfid_noralsy_state_t *)state);
}
static bool feed_noralsy(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_noralsy_state_t *)state, level, duration);
}
static uint8_t *data_noralsy(void *state) {
  return get_data((rfid_noralsy_state_t *)state);
}
static bool encode_noralsy(void *state) {
  return encoder_start((rfid_noralsy_state_t *)state);
}
static rfid_symbol_t next_noralsy(void *state) {
  return encoder_yield((rfid_noralsy_state_t *)state);
}
static bool program_noralsy(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_noralsy_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_noralsy = {
    .info = {.name = "Noralsy",
             .data_size = NORALSY_DECODED_DATA_SIZE,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_noralsy_state_t),
    .initialize = initialize_noralsy,
    .reset = reset_noralsy,
    .feed = feed_noralsy,
    .data = data_noralsy,
    .encode = encode_noralsy,
    .next = next_noralsy,
    .program = program_noralsy,
};
