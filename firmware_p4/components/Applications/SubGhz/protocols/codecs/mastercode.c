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
// Upstream 4670a4cbe84a, lib/subghz/protocols/mastercode.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_MASTERCODE";

// protocol MASTERCODE Clemsa MV1/MV12

#define DIP_P 0b11 //(+)
#define DIP_O 0b10 //(0)
#define DIP_N 0b00 //(-)

#define DIP_PATTERN "%c%c%c%c%c%c%c%c"

#define SHOW_DIP_P(dip, check_dip)                       \
  ((((dip >> 0x0) & 0x3) == check_dip) ? '*' : '_'),     \
      ((((dip >> 0x2) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x4) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x6) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x8) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xA) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xC) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xE) & 0x3) == check_dip) ? '*' : '_')

static const subghz_timing_t TIMING = {
    .te_short = 1072,
    .te_long = 2145,
    .te_delta = 150,
    .frame_bits = 36,
};

typedef enum {
  MASTERCODE_RESET = 0,
  MASTERCODE_SAVE_DURATION,
  MASTERCODE_CHECK_DURATION,
} subghz_mastercode_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2);
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  for (uint8_t i = instance->frame.data_count_bit; i > 1; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }
  if (SUBGHZ_BIT(instance->frame.data, 0)) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    instance->tx.upload[index++] =
        subghz_pulse_make(false, (uint32_t)TIMING.te_short + TIMING.te_short * 13);
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->tx.upload[index++] =
        subghz_pulse_make(false, (uint32_t)TIMING.te_long + TIMING.te_short * 13);
  }
  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case MASTERCODE_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 15) < TIMING.te_delta * 15)) {
        instance->rx.parser_step = MASTERCODE_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      }
      break;

    case MASTERCODE_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = MASTERCODE_CHECK_DURATION;
      } else {
        instance->rx.parser_step = MASTERCODE_RESET;
      }
      break;

    case MASTERCODE_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 8)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = MASTERCODE_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 8) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = MASTERCODE_SAVE_DURATION;
        } else if (DURATION_DIFF(duration, TIMING.te_short * 15) < TIMING.te_delta * 15) {
          if (DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->rx, 0);
          } else if (DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 8) {
            subghz_bits_add_bit(&instance->rx, 1);
          } else {
            instance->rx.parser_step = MASTERCODE_RESET;
          }

          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          instance->rx.parser_step = MASTERCODE_SAVE_DURATION;
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
        } else {
          instance->rx.parser_step = MASTERCODE_RESET;
        }
      } else {
        instance->rx.parser_step = MASTERCODE_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = (instance->data >> 4) & 0xFFFF;
  instance->btn = (instance->data >> 2 & 0x03);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%llX   Btn:%X\r\n"
                         "  +:   " DIP_PATTERN "\r\n"
                         "  o:   " DIP_PATTERN "\r\n"
                         "  -:   " DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint64_t)(instance->frame.data),
                         instance->frame.btn,
                         SHOW_DIP_P(instance->frame.serial, DIP_P),
                         SHOW_DIP_P(instance->frame.serial, DIP_O),
                         SHOW_DIP_P(instance->frame.serial, DIP_N));
}

const subghz_codec_ops_t g_subghz_mastercode = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 72,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
