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
// Upstream 4670a4cbe84a, lib/subghz/protocols/keyfinder2.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_KEYFINDER2";

// Frame is btn(3) | 10011 | btn(3): the button code in 3 wide symbols, a constant, then
// the same code again in narrow bits. Frames repeat back to back with no gap.
#define KEYFINDER2_TE_WIDE_SHORT 1500
#define KEYFINDER2_TE_WIDE_LONG  2500
#define KEYFINDER2_TE_WIDE_DELTA 350
#define KEYFINDER2_HEADER_BITS   3

static const subghz_timing_t TIMING = {
    .te_short = 350,
    .te_long = 1020,
    .te_delta = 150,
    .frame_bits = 11,
};

typedef enum {
  KEY_FINDER2_RESET = 0,
  KEY_FINDER2_SAVE_WIDE,
  KEY_FINDER2_CHECK_WIDE,
  KEY_FINDER2_SAVE_DURATION,
  KEY_FINDER2_CHECK_DURATION,
} subghz_key_finder2_decoder_step_t;

static const char *color(uint8_t btn) {
  switch (btn) {
    case 3:
      return "Purple";
    case 4:
      return "Blue";
    case 5:
      return "Green";
    case 6:
      return "Red";
    default:
      return "Unknown";
  }
}

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    bool wide = (i > instance->frame.data_count_bit - KEYFINDER2_HEADER_BITS);
    uint32_t te_short = wide ? KEYFINDER2_TE_WIDE_SHORT : TIMING.te_short;
    uint32_t te_long = wide ? KEYFINDER2_TE_WIDE_LONG : TIMING.te_long;

    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, te_long);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, te_short);
    }
  }

  instance->tx.size_upload = index;
  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->btn = instance->data & 0x7;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case KEY_FINDER2_RESET:
      if ((level) &&
          ((DURATION_DIFF(duration, KEYFINDER2_TE_WIDE_SHORT) < KEYFINDER2_TE_WIDE_DELTA) ||
           (DURATION_DIFF(duration, KEYFINDER2_TE_WIDE_LONG) < KEYFINDER2_TE_WIDE_DELTA))) {
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.te_last = duration;
        instance->rx.parser_step = KEY_FINDER2_CHECK_WIDE;
      }
      break;
    case KEY_FINDER2_SAVE_WIDE:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = KEY_FINDER2_CHECK_WIDE;
      } else {
        instance->rx.parser_step = KEY_FINDER2_RESET;
      }
      break;
    case KEY_FINDER2_CHECK_WIDE:
      if (!level) {
        if ((DURATION_DIFF(instance->rx.te_last, KEYFINDER2_TE_WIDE_SHORT) <
             KEYFINDER2_TE_WIDE_DELTA) &&
            (DURATION_DIFF(duration, KEYFINDER2_TE_WIDE_LONG) < KEYFINDER2_TE_WIDE_DELTA)) {
          subghz_bits_add_bit(&instance->rx, 1);
        } else if ((DURATION_DIFF(instance->rx.te_last, KEYFINDER2_TE_WIDE_LONG) <
                    KEYFINDER2_TE_WIDE_DELTA) &&
                   (DURATION_DIFF(duration, KEYFINDER2_TE_WIDE_SHORT) < KEYFINDER2_TE_WIDE_DELTA)) {
          subghz_bits_add_bit(&instance->rx, 0);
        } else {
          instance->rx.parser_step = KEY_FINDER2_RESET;
          break;
        }
        instance->rx.parser_step = (instance->rx.decode_count_bit == KEYFINDER2_HEADER_BITS)
                                       ? KEY_FINDER2_SAVE_DURATION
                                       : KEY_FINDER2_SAVE_WIDE;
      } else {
        instance->rx.parser_step = KEY_FINDER2_RESET;
      }
      break;
    case KEY_FINDER2_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = KEY_FINDER2_CHECK_DURATION;
      } else {
        instance->rx.parser_step = KEY_FINDER2_RESET;
      }
      break;
    case KEY_FINDER2_CHECK_DURATION:
      if (!level) {
        // Bit 1 is short and long timing = 350us HIGH (te_last) and 1020us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          // Bit 0 is long and short timing = 1020us HIGH (te_last) and 350us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
        } else {
          instance->rx.parser_step = KEY_FINDER2_RESET;
          break;
        }

        if (instance->rx.decode_count_bit == TIMING.frame_bits) {
          instance->frame.data = instance->rx.decode_data;
          instance->frame.data_count_bit = instance->rx.decode_count_bit;
          subghz_codec_emit(instance);
          instance->rx.parser_step = KEY_FINDER2_RESET;
        } else {
          instance->rx.parser_step = KEY_FINDER2_SAVE_DURATION;
        }
      } else {
        instance->rx.parser_step = KEY_FINDER2_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%03lX\r\n"
                         "Btn: %01X  %s",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0x7FF),
                         instance->frame.btn,
                         color(instance->frame.btn));
}

const subghz_codec_ops_t g_subghz_keyfinder2 = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 32,
    .repeat = 5,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
