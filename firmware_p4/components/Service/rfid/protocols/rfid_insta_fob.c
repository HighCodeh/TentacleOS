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

static const char *TAG = "RFID_INSTA_FOB";

#define INSTAFOB_DECODED_DATA_SIZE_BYTES (8)

#define INSTAFOB_ENCODED_DATA_SIZE_BYTES ((4 * 7) + 1)
#define INSTAFOB_ENCODED_DATA_SIZE_BITS  ((8 * 4 * 7) + 1)
#define INSTAFOB_ENCODED_DATA_OFFSET     (7)

#define INSTAFOB_BLOCK1 (0x00107060)

#define LFRFID_FREQUENCY              (125000)
#define INSTAFOB_CLOCK_PER_BIT        (32)
#define INSTAFOB_READ_LONG_TIME_BASE  (1000000 / (LFRFID_FREQUENCY / INSTAFOB_CLOCK_PER_BIT))
#define INSTAFOB_READ_SHORT_TIME_BASE (INSTAFOB_READ_LONG_TIME_BASE / 2)
#define INSTAFOB_READ_SEQTERM_TIME_BASE \
  (1000000 / (LFRFID_FREQUENCY * 32 / 50 / INSTAFOB_CLOCK_PER_BIT))
#define INSTAFOB_READ_JITTER_TIME_BASE (INSTAFOB_READ_SHORT_TIME_BASE * 40 / 100)

typedef enum {
  rfid_insta_fob_seq_term_none_state_t = 0,
  rfid_insta_fob_seq_term_s1_state_t,
  rfid_insta_fob_seq_term_s2_state_t,
  rfid_insta_fob_seq_term_s3_state_t,
  rfid_insta_fob_seq_term_s4_state_t,
  rfid_insta_fob_seq_term_s5_state_t,
  rfid_insta_fob_seq_term_s6_state_t,
  rfid_insta_fob_seq_term_smax_state_t,
} rfid_insta_fob_seq_term_state_state_t;

typedef struct {
  uint8_t data[INSTAFOB_DECODED_DATA_SIZE_BYTES];

  uint8_t encoded_data[INSTAFOB_ENCODED_DATA_SIZE_BYTES];
  uint8_t encoded_data_index;
  bool encoded_polarity;
  rfid_insta_fob_seq_term_state_state_t encoded_term_state;

  rfid_manchester_state_t decoder_manchester_state;
} rfid_insta_fob_state_t;

static uint8_t *get_data(rfid_insta_fob_state_t *protocol);
static void decoder_start(rfid_insta_fob_state_t *protocol);
static bool can_be_decoded(rfid_insta_fob_state_t *protocol);
static void decode(rfid_insta_fob_state_t *protocol);
static bool in_range(uint32_t value, uint32_t base, uint32_t jitter);
static rfid_manchester_event_t manchester_event(bool level, uint32_t duration_us);
static bool is_sequence_terminator(uint32_t duration_us);
static bool
decoder_seq_terminator(rfid_insta_fob_state_t *protocol, bool level, uint32_t duration_us);
static bool decoder_feed(rfid_insta_fob_state_t *protocol, bool level, uint32_t duration_us);
static bool encoder_start(rfid_insta_fob_state_t *protocol);
static rfid_symbol_t encoder_yield(rfid_insta_fob_state_t *protocol);
static bool write_data(rfid_insta_fob_state_t *protocol, void *data);
static void initialize_insta_fob(void *context);

static uint8_t *get_data(rfid_insta_fob_state_t *protocol) {
  return protocol->data;
}

static void decoder_start(rfid_insta_fob_state_t *protocol) {
  memset(protocol->data, 0, INSTAFOB_DECODED_DATA_SIZE_BYTES);
  memset(protocol->encoded_data, 0, INSTAFOB_ENCODED_DATA_SIZE_BYTES);
  rfid_manchester_advance(protocol->decoder_manchester_state,
                          RFID_MANCHESTER_RESET,
                          &protocol->decoder_manchester_state,
                          NULL);
  protocol->encoded_polarity = false;
  protocol->encoded_term_state = rfid_insta_fob_seq_term_none_state_t;
}

static bool can_be_decoded(rfid_insta_fob_state_t *protocol) {
  return rfid_bits_get_bits_32(protocol->encoded_data, INSTAFOB_ENCODED_DATA_OFFSET, 32) ==
         INSTAFOB_BLOCK1;
}

static void decode(rfid_insta_fob_state_t *protocol) {
  rfid_bits_copy(protocol->data,
                 0,
                 protocol->encoded_data,
                 (rfid_bits_span_t){INSTAFOB_ENCODED_DATA_OFFSET, 64});
}

static bool in_range(uint32_t value, uint32_t base, uint32_t jitter) {
  return (value > (base - jitter)) && (value < (base + jitter));
}

static rfid_manchester_event_t manchester_event(bool level, uint32_t duration_us) {
  rfid_manchester_event_t event = RFID_MANCHESTER_RESET;

  if (in_range(duration_us, INSTAFOB_READ_SHORT_TIME_BASE, INSTAFOB_READ_JITTER_TIME_BASE)) {
    if (!level) {
      event = RFID_MANCHESTER_SHORT_HIGH;
    } else {
      event = RFID_MANCHESTER_SHORT_LOW;
    }
  } else if (in_range(duration_us, INSTAFOB_READ_LONG_TIME_BASE, INSTAFOB_READ_JITTER_TIME_BASE)) {
    if (!level) {
      event = RFID_MANCHESTER_LONG_HIGH;
    } else {
      event = RFID_MANCHESTER_LONG_LOW;
    }
  }

  return event;
}

static bool is_sequence_terminator(uint32_t duration_us) {
  return in_range(duration_us, INSTAFOB_READ_SEQTERM_TIME_BASE, INSTAFOB_READ_JITTER_TIME_BASE);
}

static bool
decoder_seq_terminator(rfid_insta_fob_state_t *protocol, bool level, uint32_t duration_us) {
  bool decoded_signal = false;
  rfid_manchester_event_t event = manchester_event(level, duration_us);

  if (level && is_sequence_terminator(duration_us)) {
    protocol->encoded_term_state = rfid_insta_fob_seq_term_s3_state_t;
  } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s3_state_t) {
    if (event == RFID_MANCHESTER_SHORT_HIGH) {
      protocol->encoded_term_state = rfid_insta_fob_seq_term_s4_state_t;
    } else {
      protocol->encoded_term_state = rfid_insta_fob_seq_term_none_state_t;
    }
  } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s4_state_t) {
    if (event == RFID_MANCHESTER_LONG_LOW) {
      protocol->encoded_term_state = rfid_insta_fob_seq_term_s6_state_t;
    } else {
      protocol->encoded_term_state = rfid_insta_fob_seq_term_none_state_t;
    }
  } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s6_state_t) {
    if (can_be_decoded(protocol)) {
      decode(protocol);
      decoded_signal = true;

      ESP_LOGD(TAG, "Frame candidate checked");

      memset(protocol->encoded_data, 0, INSTAFOB_ENCODED_DATA_SIZE_BYTES);
      protocol->encoded_polarity = false;
    } else {
      ESP_LOGD(TAG, "Frame candidate checked");
    }

    protocol->encoded_term_state = rfid_insta_fob_seq_term_none_state_t;
  } else {
  }

  return decoded_signal;
}

static bool decoder_feed(rfid_insta_fob_state_t *protocol, bool level, uint32_t duration_us) {
  bool decoded_signal = false;
  rfid_manchester_event_t event = manchester_event(level, duration_us);

  if (protocol->encoded_term_state || event == RFID_MANCHESTER_RESET) {
    return decoder_seq_terminator(protocol, level, duration_us);
  }

  bool data;
  bool data_ok = rfid_manchester_advance(
      protocol->decoder_manchester_state, event, &protocol->decoder_manchester_state, &data);

  if (data_ok) {
    protocol->encoded_polarity = false;

    rfid_bits_push_bit(protocol->encoded_data, INSTAFOB_ENCODED_DATA_SIZE_BYTES, data);

#ifdef INSTAFOB_CHECK_AS_WE_GO
    if (can_be_decoded(protocol)) {
      decode(protocol);
      decoded_signal = true;

      memset(protocol->encoded_data, 0, INSTAFOB_ENCODED_DATA_SIZE_BYTES);
      protocol->encoded_polarity = false;
    }
#endif
  } else {
    if (protocol->encoded_polarity) {
      memset(protocol->encoded_data, 0, INSTAFOB_ENCODED_DATA_SIZE_BYTES);
      rfid_bits_push_bit(protocol->encoded_data, INSTAFOB_ENCODED_DATA_SIZE_BYTES, 1);
    }

    protocol->encoded_polarity = true;
  }

  return decoded_signal;
}

static bool encoder_start(rfid_insta_fob_state_t *protocol) {
  uint32_t block1 = rfid_bits_get_bits_32(protocol->data, 0, 32);
  if (block1 != INSTAFOB_BLOCK1) {
    ESP_LOGE(TAG,
             "Block 1 has wrong data (%08lx). Updating to %08lx.",
             block1,
             (uint32_t)INSTAFOB_BLOCK1);

    rfid_bits_num_to_bytes_be(INSTAFOB_BLOCK1, 4, protocol->data);
  }

  memset(protocol->encoded_data, 0, INSTAFOB_ENCODED_DATA_SIZE_BYTES);

  rfid_bits_copy(protocol->encoded_data,
                 0,
                 protocol->data,
                 (rfid_bits_span_t){0, 8 * INSTAFOB_DECODED_DATA_SIZE_BYTES});

  protocol->encoded_data_index = 0;
  protocol->encoded_polarity = true;
  protocol->encoded_term_state = rfid_insta_fob_seq_term_none_state_t;

  return true;
}

static rfid_symbol_t encoder_yield(rfid_insta_fob_state_t *protocol) {
  bool level = rfid_bits_get_bit(protocol->encoded_data, protocol->encoded_data_index);
  uint32_t duration_cycles = INSTAFOB_CLOCK_PER_BIT / 2;

  if (protocol->encoded_term_state == rfid_insta_fob_seq_term_none_state_t) {
    if (protocol->encoded_polarity) {
      protocol->encoded_polarity = false;
    } else {
      level = !level;

      protocol->encoded_polarity = true;
      protocol->encoded_data_index++;
      if (protocol->encoded_data_index == (INSTAFOB_ENCODED_DATA_SIZE_BITS - 1)) {
        protocol->encoded_term_state = rfid_insta_fob_seq_term_s1_state_t;
      }
    }
  } else {
    if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s1_state_t) {
      level = true;
    } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s2_state_t) {
      level = !true;
    } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s3_state_t) {
      level = true;
      duration_cycles = INSTAFOB_CLOCK_PER_BIT * 50 / 32;
    } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s4_state_t) {
      level = false;
    } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s5_state_t) {
      level = true;
    } else if (protocol->encoded_term_state == rfid_insta_fob_seq_term_s6_state_t) {
      level = true;
    }

    protocol->encoded_term_state++;

    if (protocol->encoded_term_state == rfid_insta_fob_seq_term_smax_state_t) {
      protocol->encoded_term_state = rfid_insta_fob_seq_term_none_state_t;
      protocol->encoded_data_index = 0;
      protocol->encoded_polarity = true;
    }
  }

  return rfid_symbol_make(level, duration_cycles);
}

static bool write_data(rfid_insta_fob_state_t *protocol, void *data) {
  rfid_program_plan_t *request = (rfid_program_plan_t *)data;
  bool result = false;

  encoder_start(protocol);

  if (request->target == RFID_PROGRAM_T5577) {
    request->t5577.block[0] = (RFID_T5577_MODULATION_MANCHESTER | RFID_T5577_BITRATE_RF_32 |
                               RFID_T5577_ST_TERMINATOR | (7 << RFID_T5577_MAXBLOCK_SHIFT));
    request->t5577.block[1] = rfid_bits_get_bits_32(protocol->encoded_data, 0, 32);
    request->t5577.block[2] = rfid_bits_get_bits_32(protocol->encoded_data, 32, 32);

    for (int i = 3; i < 8; i++) {
      request->t5577.block[i] = 0;
    }
    request->t5577.count = 8;
    result = true;

    ESP_LOGD(TAG,
             "block[0]: %08lx block[1]: %08lx block[2]: %08lx",
             request->t5577.block[0],
             request->t5577.block[1],
             request->t5577.block[2]);
  }
  return result;
}

static void initialize_insta_fob(void *context) {
  rfid_insta_fob_state_t *protocol = context;
  rfid_bits_num_to_bytes_be(INSTAFOB_BLOCK1, 4, protocol->data);

  ESP_LOGD(TAG, "Initialized protocol state");
}
static void reset_insta_fob(void *state) {
  decoder_start((rfid_insta_fob_state_t *)state);
}
static bool feed_insta_fob(void *state, bool level, uint32_t duration) {
  return decoder_feed((rfid_insta_fob_state_t *)state, level, duration);
}
static uint8_t *data_insta_fob(void *state) {
  return get_data((rfid_insta_fob_state_t *)state);
}
static bool encode_insta_fob(void *state) {
  return encoder_start((rfid_insta_fob_state_t *)state);
}
static rfid_symbol_t next_insta_fob(void *state) {
  return encoder_yield((rfid_insta_fob_state_t *)state);
}
static bool program_insta_fob(void *state, rfid_program_plan_t *plan) {
  return write_data((rfid_insta_fob_state_t *)state, plan);
}
const rfid_protocol_ops_t rfid_ops_insta_fob = {
    .info = {.name = "InstaFob",
             .data_size = INSTAFOB_DECODED_DATA_SIZE_BYTES,
             .confirmations = 3,
             .has_ask = true,
             .has_psk = false},
    .state_size = sizeof(rfid_insta_fob_state_t),
    .initialize = initialize_insta_fob,
    .reset = reset_insta_fob,
    .feed = feed_insta_fob,
    .data = data_insta_fob,
    .encode = encode_insta_fob,
    .next = next_insta_fob,
    .program = program_insta_fob,
};
