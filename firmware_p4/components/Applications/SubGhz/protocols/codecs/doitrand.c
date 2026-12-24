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
// Upstream 4670a4cbe84a, lib/subghz/protocols/doitrand.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_DOITRAND";

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c%c"
#define CNT_TO_DIP(dip)                                                                   \
  (dip & 0x0001 ? '1' : '0'), (dip & 0x0100 ? '1' : '0'), (dip & 0x0080 ? '1' : '0'),     \
      (dip & 0x0040 ? '1' : '0'), (dip & 0x0020 ? '1' : '0'), (dip & 0x1000 ? '1' : '0'), \
      (dip & 0x0800 ? '1' : '0'), (dip & 0x0400 ? '1' : '0'), (dip & 0x0200 ? '1' : '0'), \
      (dip & 0x0002 ? '1' : '0')

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 1100,
    .te_delta = 150,
    .frame_bits = 37,
};

typedef enum {
  DOITRAND_RESET = 0,
  DOITRAND_FOUND_START_BIT,
  DOITRAND_SAVE_DURATION,
  DOITRAND_CHECK_DURATION,
} subghz_doitrand_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 62);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 2 - 100);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    }
  }
  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case DOITRAND_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 62) < TIMING.te_delta * 30)) {
        instance->rx.parser_step = DOITRAND_FOUND_START_BIT;
      }
      break;
    case DOITRAND_FOUND_START_BIT:
      if (level && (DURATION_DIFF(duration, (TIMING.te_short * 2)) < TIMING.te_delta * 3)) {
        // Found start bit
        instance->rx.parser_step = DOITRAND_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = DOITRAND_RESET;
      }
      break;
    case DOITRAND_SAVE_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_short * 10 + TIMING.te_delta)) {
          instance->rx.parser_step = DOITRAND_FOUND_START_BIT;
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          break;
        } else {
          instance->rx.te_last = duration;
          instance->rx.parser_step = DOITRAND_CHECK_DURATION;
        }
      }
      break;
    case DOITRAND_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = DOITRAND_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 3) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = DOITRAND_SAVE_DURATION;
        } else {
          instance->rx.parser_step = DOITRAND_RESET;
        }
      } else {
        instance->rx.parser_step = DOITRAND_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  /*
   *               67892345   0      k    1
   * 0000082F5F => 00000000000000000 10 000010111101011111
   * 0002082F5F => 00000000000100000 10 000010111101011111
   * 0200082F5F => 00010000000000000 10 000010111101011111
   * 0400082F5F => 00100000000000000 10 000010111101011111
   * 0800082F5F => 01000000000000000 10 000010111101011111
   * 1000082F5F => 10000000000000000 10 000010111101011111
   * 0020082F5F => 00000001000000000 10 000010111101011111
   * 0040082F5F => 00000010000000000 10 000010111101011111
   * 0080082F5F => 00000100000000000 10 000010111101011111
   * 0100082F5F => 00001000000000000 10 000010111101011111
   * 000008AF5F => 00000000000000000 10 001010111101011111
   * 1FE208AF5F => 11111111000100000 10 001010111101011111
   *
   * 0...9 - DIP
   * k- KEY
   */
  instance->cnt = (instance->data >> 24) | ((instance->data >> 15) & 0x1);
  instance->btn = ((instance->data >> 18) & 0x3);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%02lX%08lX\r\n"
                         "Btn:%X\r\n"
                         "DIP:" DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data >> 32) & 0xFFFFFFFF,
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.btn,
                         CNT_TO_DIP(instance->frame.cnt));
}

const subghz_codec_ops_t g_subghz_doitrand = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
