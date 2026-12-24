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
// Upstream 4670a4cbe84a, lib/subghz/protocols/linear.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_LINEAR";

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c%c"
#define DATA_TO_DIP(dip)                                                                  \
  (dip & 0x0200 ? '1' : '0'), (dip & 0x0100 ? '1' : '0'), (dip & 0x0080 ? '1' : '0'),     \
      (dip & 0x0040 ? '1' : '0'), (dip & 0x0020 ? '1' : '0'), (dip & 0x0010 ? '1' : '0'), \
      (dip & 0x0008 ? '1' : '0'), (dip & 0x0004 ? '1' : '0'), (dip & 0x0002 ? '1' : '0'), \
      (dip & 0x0001 ? '1' : '0')

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1500,
    .te_delta = 350,
    .frame_bits = 10,
};

typedef enum {
  LINEAR_RESET = 0,
  LINEAR_SAVE_DURATION,
  LINEAR_CHECK_DURATION,
} subghz_linear_decoder_step_t;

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

    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 42);
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 44);
  }

  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;
  switch (instance->rx.parser_step) {
    case LINEAR_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 42) < TIMING.te_delta * 15)) {
        // Found header Linear
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = LINEAR_SAVE_DURATION;
      }
      break;
    case LINEAR_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = LINEAR_CHECK_DURATION;
      } else {
        instance->rx.parser_step = LINEAR_RESET;
      }
      break;
    case LINEAR_CHECK_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 5)) {
          instance->rx.parser_step = LINEAR_RESET;
          // checking that the duration matches the guardtime
          if (DURATION_DIFF(duration, TIMING.te_short * 42) > TIMING.te_delta * 15) {
            break;
          }
          if (DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->rx, 0);
          } else if (DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.serial = 0x0;
            instance->frame.btn = 0x0;

            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          break;
        }

        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = LINEAR_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = LINEAR_SAVE_DURATION;
        } else {
          instance->rx.parser_step = LINEAR_RESET;
        }
      } else {
        instance->rx.parser_step = LINEAR_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  // Protocol is actually implemented wrong way around, bits are inverted.
  // Instead of fixing it and breaking old saved remotes,
  // only the display here is inverted (~) to show correct values.
  uint32_t code_found_lo = ~instance->frame.data & 0x00000000000003ff;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(~instance->frame.data, instance->frame.data_count_bit);

  uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000000003ff;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%03lX\r\n"
                         "Yek:0x%03lX\r\n"
                         "DIP:" DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         code_found_lo,
                         code_found_reverse_lo,
                         DATA_TO_DIP(code_found_lo));
}

const subghz_codec_ops_t g_subghz_linear = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 28,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
