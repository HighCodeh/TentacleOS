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
// Upstream 4670a4cbe84a, lib/subghz/protocols/allstar_firefly.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_ALLSTAR_FIREFLY";

#define DIP_P 0b11 //(+)
#define DIP_O 0b10 //(0)
#define DIP_N 0b00 //(-)

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c"

#define SHOW_DIP_P(dip, check_dip)                       \
  ((((dip >> 0x10) & 0x3) == check_dip) ? '*' : '_'),    \
      ((((dip >> 0xE) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xC) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xA) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x8) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x6) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x4) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x2) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x0) & 0x3) == check_dip) ? '*' : '_')

static const subghz_timing_t TIMING = {
    .te_short = 600,
    .te_long = 4000,
    .te_delta = 300,
    .frame_bits = 18,
};

typedef enum {
  ALLSTAR_FIREFLY_RESET = 0,
  ALLSTAR_FIREFLY_SAVE_DURATION,
  ALLSTAR_FIREFLY_CHECK_DURATION,
} subghz_allstar_firefly_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)(TIMING.te_short * 50) + 400);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)(TIMING.te_short * 50) + 400);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  return subghz_frame_prepare(context, fields, TIMING.frame_bits, build_waveform);
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  // Allstar Firefly Decoder
  // 2026 - by @jlaughter
  // Remake to match other protocols code base - @xMasterX (MMX)

  switch (instance->rx.parser_step) {
    case ALLSTAR_FIREFLY_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 50) < TIMING.te_delta * 5)) {
        // 30k us
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = ALLSTAR_FIREFLY_SAVE_DURATION;
      }
      break;
    case ALLSTAR_FIREFLY_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = ALLSTAR_FIREFLY_CHECK_DURATION;
      } else {
        instance->rx.parser_step = ALLSTAR_FIREFLY_RESET;
      }
      break;
    case ALLSTAR_FIREFLY_CHECK_DURATION:
      if (!level) {
        // Bit 1 is long and short timing = 4000us HIGH (te_last) and 600us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = ALLSTAR_FIREFLY_SAVE_DURATION;
          // Bit 0 is short and long timing = 600us HIGH (te_last) and 4000us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = ALLSTAR_FIREFLY_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, TIMING.te_short * 50) < TIMING.te_delta * 5) {
          // Found next GAP and add bit 0 or 1
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          // If got 18 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = ALLSTAR_FIREFLY_RESET;
        } else {
          instance->rx.parser_step = ALLSTAR_FIREFLY_RESET;
        }
      } else {
        instance->rx.parser_step = ALLSTAR_FIREFLY_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  return subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%05lX Yek:0x%05lX\r\n"
                         "  +:   " DIP_PATTERN "\r\n"
                         "  o:   " DIP_PATTERN "\r\n"
                         "  -:   " DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFF),
                         (uint32_t)(code_found_reverse & 0xFFFFF),
                         SHOW_DIP_P(instance->frame.data, DIP_P),
                         SHOW_DIP_P(instance->frame.data, DIP_O),
                         SHOW_DIP_P(instance->frame.data, DIP_N));
}

const subghz_codec_ops_t g_subghz_allstar_firefly = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 5,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
