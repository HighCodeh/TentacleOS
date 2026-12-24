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
// Upstream 4670a4cbe84a, lib/subghz/protocols/freezer.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_FREEZER";

static const subghz_timing_t TIMING = {
    .te_short = 250,
    .te_long = 500,
    .te_delta = 120,
    .frame_bits = 24,
};

/*
 * 433.92MHz OOK. One short high that belongs to no cell, then 24 (low, high) cells, closed by
 * a carrier-off gap: short low with long high is a 1, long low with short high a 0.
 *
 * The symbols are classified by a split rather than by DURATION_DIFF windows because the
 * measured classes, 158..359 and 392..594, are only 33us apart while each spreads over 200us -
 * a symmetric delta wide enough for the spread would have to overlap.
 *
 * FREEZER_SYMBOL_MAX is what keeps this clear of Princeton: Princeton's long symbol is 1170us
 * nominal and 1509..1729 measured, so refusing everything over 700us means a Princeton frame
 * can never complete a Freezer one however the gaps line up. The reverse cannot happen either,
 * since no Freezer pulse reaches Princeton's long window at 870us.
 */
#define FREEZER_SYMBOL_MIN   120
#define FREEZER_SYMBOL_SPLIT 375 // short at or under, long above
#define FREEZER_SYMBOL_MAX   700

/* The first frame of a press follows a much longer idle than the 8.9ms between frames, so the
 * end of a frame is a minimum rather than a window. */
#define FREEZER_GAP_MIN_TE   30
#define FREEZER_GAP_MIN      ((uint32_t)TIMING.te_short * FREEZER_GAP_MIN_TE)
#define FREEZER_GAP_DURATION ((uint32_t)TIMING.te_short * 36)

typedef struct {
  subghz_codec_state_t state;
  uint64_t last_data;
} subghz_freezer_rx_t;

typedef enum {
  FREEZER_RESET = 0,
  FREEZER_START,
  FREEZER_SAVE_DURATION,
  FREEZER_CHECK_DURATION,
} subghz_freezer_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = (instance->data >> 4) & 0xFFFFF;
  instance->btn = instance->data & 0xF;
}

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);
  size_t index = 0;

  // The lone short high the decoder steps over before the first cell
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      // Bit 1: short low then long high
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    } else {
      // Bit 0: long low then short high
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    }
  }

  instance->tx.upload[index++] = subghz_pulse_make(false, FREEZER_GAP_DURATION);

  instance->tx.size_upload = index;
  return true;
}

static void reset(void *context) {
  subghz_freezer_rx_t *instance = context;
  instance->state.rx.parser_step = FREEZER_RESET;
  instance->last_data = 0;
}

static bool is_short(uint32_t duration) {
  return (duration >= FREEZER_SYMBOL_MIN) && (duration <= FREEZER_SYMBOL_SPLIT);
}

static bool is_long(uint32_t duration) {
  return (duration > FREEZER_SYMBOL_SPLIT) && (duration <= FREEZER_SYMBOL_MAX);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_freezer_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case FREEZER_RESET:
      if ((!level) && (duration >= FREEZER_GAP_MIN)) {
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = FREEZER_START;
      }
      break;

    case FREEZER_START:
      if (level && is_short(duration)) {
        instance->state.rx.parser_step = FREEZER_SAVE_DURATION;
      } else {
        instance->state.rx.parser_step = FREEZER_RESET;
      }
      break;

    case FREEZER_SAVE_DURATION: // a cell opens on the low
      if (level) {
        instance->state.rx.parser_step = FREEZER_RESET;
        break;
      }
      if (duration >= FREEZER_GAP_MIN) {
        /* Only a code that arrived twice running is reported: a remote repeats its frame
         * for as long as the button is held, a stray run of plausible cells does not. */
        if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) &&
            (instance->state.rx.decode_data == instance->last_data) && instance->last_data) {
          instance->state.frame.data = instance->state.rx.decode_data;
          instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

          subghz_codec_emit(&instance->state);
        }
        if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
          instance->last_data = instance->state.rx.decode_data;
        } else {
          instance->last_data = 0;
        }
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = FREEZER_START;
        break;
      }
      instance->state.rx.te_last = duration;
      instance->state.rx.parser_step = FREEZER_CHECK_DURATION;
      break;

    case FREEZER_CHECK_DURATION: // and closes on the high
      if (!level) {
        instance->state.rx.parser_step = FREEZER_RESET;
        break;
      }
      if (is_short(instance->state.rx.te_last) && is_long(duration)) {
        subghz_bits_add_bit(&instance->state.rx, 1);
        instance->state.rx.parser_step = FREEZER_SAVE_DURATION;
      } else if (is_long(instance->state.rx.te_last) && is_short(duration)) {
        subghz_bits_add_bit(&instance->state.rx, 0);
        instance->state.rx.parser_step = FREEZER_SAVE_DURATION;
      } else {
        instance->last_data = 0;
        instance->state.rx.parser_step = FREEZER_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_freezer_rx_t *instance = context;

  check_remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%06lX\r\n"
                         "Sn:0x%05lX Btn:%X\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFFFFF),
                         instance->state.frame.serial,
                         instance->state.frame.btn);
}

const subghz_codec_ops_t g_subghz_freezer = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_freezer_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 64,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
