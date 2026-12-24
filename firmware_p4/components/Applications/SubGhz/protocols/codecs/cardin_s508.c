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

// Protocol logic adapted from RogueMaster / Flipper Zero contributors (GPLv3).
// Upstream 4670a4cbe84a, lib/subghz/protocols/cardin_s508.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_CARDIN_S508";

/*
 * Only frame_bits (the stored payload length) is used from here;
 * the nominal half-bit is ~100us (bit cell ~200us) but the on-air pulse widths
 * are asymmetric (see the per-level bands below), so classification does NOT go
 * through te_short/te_long/te_delta.
 */
static const subghz_timing_t TIMING = {
    .te_short = 100,
    .te_long = 200,
    .te_delta = 50,
    .frame_bits = 128,
};

/*
 * Per-level Manchester timing bands, measured from a real FM12K capture.
 * The 2-FSK slicer is duty-cycle biased: a half-bit reads ~110-150us HIGH but
 * only ~75-120us LOW, and a full cell ~225us HIGH / ~175us LOW. A single
 * symmetric threshold can't separate a short HIGH (~150) from a long LOW (~175),
 * so HIGH and LOW get their own short/long boundaries. Anything outside these
 * bands (noise spike, inter-burst gap, the wakeup burst) re-syncs the decoder.
 */
#define CARDIN_S508_PULSE_MIN    40
#define CARDIN_S508_HI_SHORT_MAX 165
#define CARDIN_S508_HI_LONG_MAX  340
#define CARDIN_S508_LO_SHORT_MAX 135
#define CARDIN_S508_LO_LONG_MAX  300

/* 12-bit fixed sync 110011110100 and its bitwise complement. We accept either:
 * the repo's subghz_manchester_advance has a fixed polarity that (as the real capture
 * confirms) decodes Cardin's "1 = high-then-low" convention as the COMPLEMENT,
 * so we lock whichever form appears and, when it was the complement, invert the
 * 128 payload bits so the reported codeword is always canonical (begins with
 * 110011110100). The long constant-bit preamble before the sync establishes
 * Manchester phase. */
#define CARDIN_S508_SYNC         0x0CF4u
#define CARDIN_S508_SYNC_INV     0x030Bu
#define CARDIN_S508_SYNC_MASK    0x0FFFu
#define CARDIN_S508_PAYLOAD_BITS 128u

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
  uint16_t sync_shift;    /* rolling 12-bit window while hunting for the sync */
  uint16_t payload_count; /* payload bits collected since the sync locked */
  uint64_t payload_hi;    /* payload bits [127:64] */
  uint64_t payload_lo;    /* payload bits [63:0] */
  bool sync_locked;       /* sync seen, now collecting the 128-bit payload */
  bool inverted;          /* sync matched the complement -> invert the payload */
} subghz_cardin_s508_rx_t;

/* Decode-only: no encoder. Mirrors the iDo 117/111 decode-only protocol. */

/* ------------------------------- decoder -------------------------------- */

static void rx_reset_accumulators(subghz_cardin_s508_rx_t *instance) {
  instance->sync_shift = 0;
  instance->sync_locked = false;
  instance->inverted = false;
  instance->payload_hi = 0;
  instance->payload_lo = 0;
  instance->payload_count = 0;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static void reset(void *context) {
  subghz_cardin_s508_rx_t *instance = context;
  rx_reset_accumulators(instance);
}

/* One decoded Manchester bit: while hunting, slide it into the 12-bit window and
 * watch for the sync; once locked, shift it into the 128-bit payload and publish
 * a frame when 128 bits are in. */
static void rx_add_bit(subghz_cardin_s508_rx_t *instance, bool bit) {
  if (!instance->sync_locked) {
    instance->sync_shift = ((instance->sync_shift << 1) | (bit ? 1u : 0u)) & CARDIN_S508_SYNC_MASK;
    if (instance->sync_shift == CARDIN_S508_SYNC) {
      instance->sync_locked = true;
      instance->inverted = false;
    } else if (instance->sync_shift == CARDIN_S508_SYNC_INV) {
      instance->sync_locked = true;
      instance->inverted = true;
    } else {
      return;
    }
    instance->payload_hi = 0;
    instance->payload_lo = 0;
    instance->payload_count = 0;
    return;
  }

  instance->payload_hi = (instance->payload_hi << 1) | (instance->payload_lo >> 63);
  instance->payload_lo = (instance->payload_lo << 1) | (bit ? 1u : 0u);
  if (++instance->payload_count < CARDIN_S508_PAYLOAD_BITS) {
    return;
  }

  uint64_t hi = instance->inverted ? ~instance->payload_hi : instance->payload_hi;
  uint64_t lo = instance->inverted ? ~instance->payload_lo : instance->payload_lo;
  instance->state.frame.data = lo;
  instance->state.frame.data_2 = hi;
  instance->state.frame.data_count_bit = CARDIN_S508_PAYLOAD_BITS;
  /* keep the decoder block in sync for hashing */
  instance->state.rx.decode_data = lo;
  instance->state.rx.decode_count_bit = CARDIN_S508_PAYLOAD_BITS;
  subghz_codec_emit(&instance->state);
  /* ready to catch the next repeat of the same press */
  instance->sync_locked = false;
  instance->sync_shift = 0;
}

/* Classify one pulse into a Manchester short/long event using per-level bands.
 * Returns false (caller re-syncs) for anything outside the bit bands. */
static bool rx_classify(bool level, uint32_t duration, bool *is_short) {
  if (duration < CARDIN_S508_PULSE_MIN)
    return false;
  uint32_t short_max = level ? CARDIN_S508_HI_SHORT_MAX : CARDIN_S508_LO_SHORT_MAX;
  uint32_t long_max = level ? CARDIN_S508_HI_LONG_MAX : CARDIN_S508_LO_LONG_MAX;
  if (duration < short_max) {
    *is_short = true;
    return true;
  }
  if (duration < long_max) {
    *is_short = false;
    return true;
  }
  return false;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_cardin_s508_rx_t *instance = context;

  bool is_short;
  if (!rx_classify(level, duration, &is_short)) {
    /* gap / wakeup burst / noise: re-sync and keep scanning for the sync */
    rx_reset_accumulators(instance);
    return;
  }

  subghz_manchester_event_t event;
  if (is_short) {
    event = level ? SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH : SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
  } else {
    event = level ? SUBGHZ_MANCHESTER_EVENT_LONG_HIGH : SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
  }
  bool data;
  if (subghz_manchester_advance(
          instance->manchester_saved_state, event, &instance->manchester_saved_state, &data)) {
    rx_add_bit(instance, data);
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_cardin_s508_rx_t *instance = context;
  /* generic_serialize writes Bit + the low 64 bits as "Key"; the high 64 bits
   * (data_2) need an extra field, same pattern as kinggates_stylo_4k. */
  esp_err_t ret = subghz_frame_write(&instance->state.frame, fields);

  uint8_t key_data[sizeof(uint64_t)] = {0};
  for (size_t i = 0; i < sizeof(uint64_t); i++) {
    key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data_2 >> (i * 8)) & 0xFF;
  }
  if ((ret == ESP_OK) && !subghz_fields_write_hex(fields, "Data", key_data, sizeof(uint64_t))) {
    ret = ESP_ERR_INVALID_ARG;
  }
  return ret;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_cardin_s508_rx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->state.frame.data_2 = 0;
    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | key_data[i];
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_cardin_s508_rx_t *instance = context;
  /* Opaque, rolling AES-128 payload: show the constant sync and the 128-bit
   * codeword hex; deliberately no serial/button/counter (none exist in the
   * clear) and no TX. */
  subghz_text_cat_printf(output,
                         "%s\r\n"
                         "Rolling (AES-128)\r\n"
                         "Sync:110011110100\r\n"
                         "Key:%08lX%08lX%08lX%08lX\r\n",
                         instance->state.frame.protocol_name,
                         (uint32_t)(instance->state.frame.data_2 >> 32),
                         (uint32_t)(instance->state.frame.data_2 & 0xFFFFFFFF),
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF));
}

static void init_rx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_cardin_s508_rx_t *instance = context;
  rx_reset_accumulators(instance);
}

const subghz_codec_ops_t g_subghz_cardin_s508 = {
    .decoder_size = sizeof(subghz_cardin_s508_rx_t),
    .init_rx = init_rx,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
};
