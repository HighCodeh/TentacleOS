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
// Upstream 4670a4cbe84a, lib/subghz/protocols/holtek.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HOLTEK";

/*
 * Help
 * https://pdf1.alldatasheet.com/datasheet-pdf/view/82103/HOLTEK/HT640.html
 * https://fccid.io/OJM-CMD-HHLR-XXXA
 *
 */

#define HOLTEK_HEADER_MASK 0xF000000000
#define HOLTEK_HEADER      0x5000000000

static const subghz_timing_t TIMING = {
    .te_short = 430,
    .te_long = 870,
    .te_delta = 100,
    .frame_bits = 40,
};

typedef enum {
  HOLTEK_RESET = 0,
  HOLTEK_FOUND_START_BIT,
  HOLTEK_SAVE_DURATION,
  HOLTEK_CHECK_DURATION,
} subghz_holtek_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 36);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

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
    case HOLTEK_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 36) < TIMING.te_delta * 36)) {
        instance->rx.parser_step = HOLTEK_FOUND_START_BIT;
      }
      break;
    case HOLTEK_FOUND_START_BIT:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        // Found StartBit
        instance->rx.parser_step = HOLTEK_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = HOLTEK_RESET;
      }
      break;
    case HOLTEK_SAVE_DURATION:

      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_short * 10 + TIMING.te_delta)) {
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            if ((instance->rx.decode_data & HOLTEK_HEADER_MASK) == HOLTEK_HEADER) {
              instance->frame.data = instance->rx.decode_data;
              instance->frame.data_count_bit = instance->rx.decode_count_bit;

              subghz_codec_emit(instance);
            }
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = HOLTEK_FOUND_START_BIT;
          break;
        } else {
          instance->rx.te_last = duration;

          instance->rx.parser_step = HOLTEK_CHECK_DURATION;
        }
      } else {
        instance->rx.parser_step = HOLTEK_RESET;
      }
      break;
    case HOLTEK_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = HOLTEK_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 2) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = HOLTEK_SAVE_DURATION;
        } else {
          instance->rx.parser_step = HOLTEK_RESET;
        }
      } else {
        instance->rx.parser_step = HOLTEK_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  if ((instance->data & HOLTEK_HEADER_MASK) == HOLTEK_HEADER) {
    instance->serial = subghz_bits_reverse_key((instance->data >> 16) & 0xFFFFF, 20);
    uint16_t btn = instance->data & 0xFFFF;
    if ((btn & 0xf) != 0xA) {
      instance->btn = 0x1 << 4 | (btn & 0xF);
    } else if (((btn >> 4) & 0xF) != 0xA) {
      instance->btn = 0x2 << 4 | ((btn >> 4) & 0xF);
    } else if (((btn >> 8) & 0xF) != 0xA) {
      instance->btn = 0x3 << 4 | ((btn >> 8) & 0xF);
    } else if (((btn >> 12) & 0xF) != 0xA) {
      instance->btn = 0x4 << 4 | ((btn >> 12) & 0xF);
    } else {
      instance->btn = 0;
    }
  } else {
    instance->serial = 0;
    instance->btn = 0;
    instance->cnt = 0;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Sn:0x%05lX Btn:%X ",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)((instance->frame.data >> 32) & 0xFFFFFFFF),
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.serial,
                         instance->frame.btn >> 4);

  if ((instance->frame.btn & 0xF) == 0xE) {
    subghz_text_cat_printf(output, "ON\r\n");
  } else if ((instance->frame.btn & 0xF) == 0xB) {
    subghz_text_cat_printf(output, "OFF\r\n");
  }
}

const subghz_codec_ops_t g_subghz_holtek = {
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
