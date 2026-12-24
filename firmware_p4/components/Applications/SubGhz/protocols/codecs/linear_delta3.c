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
// Upstream 4670a4cbe84a, lib/subghz/protocols/linear_delta3.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_LINEAR_DELTA3";

#define DIP_PATTERN "%c%c%c%c%c%c%c%c"
#define DATA_TO_DIP(dip)                                                                  \
  (dip & 0x0080 ? '0' : '1'), (dip & 0x0040 ? '0' : '1'), (dip & 0x0020 ? '0' : '1'),     \
      (dip & 0x0010 ? '0' : '1'), (dip & 0x0008 ? '0' : '1'), (dip & 0x0004 ? '0' : '1'), \
      (dip & 0x0002 ? '0' : '1'), (dip & 0x0001 ? '0' : '1')

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 2000,
    .te_delta = 150,
    .frame_bits = 8,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t last_data;
} subghz_linear_delta3_rx_t;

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
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 7);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }

  if (SUBGHZ_BIT(instance->frame.data, 0)) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

    instance->tx.upload[index] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 73);
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);

    instance->tx.upload[index] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 70);
  }

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  return subghz_frame_prepare(context, fields, TIMING.frame_bits, build_waveform);
}

static void reset(void *context) {
  subghz_linear_delta3_rx_t *instance = context;
  instance->state.rx.parser_step = LINEAR_RESET;
  instance->last_data = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_linear_delta3_rx_t *instance = context;
  switch (instance->state.rx.parser_step) {
    case LINEAR_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 70) < TIMING.te_delta * 24)) {
        // Found header Linear
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = LINEAR_SAVE_DURATION;
      }
      break;
    case LINEAR_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = LINEAR_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = LINEAR_RESET;
      }
      break;
    case LINEAR_CHECK_DURATION:
      if (!level) {
        if (duration >= (TIMING.te_short * 10)) {
          instance->state.rx.parser_step = LINEAR_RESET;
          if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->state.rx, 1);
          } else if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->state.rx, 0);
          }
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            if ((instance->last_data == instance->state.rx.decode_data) && instance->last_data) {
              instance->state.frame.serial = 0x0;
              instance->state.frame.btn = 0x0;

              instance->state.frame.data = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

              subghz_codec_emit(&instance->state);
            }
            instance->state.rx.parser_step = LINEAR_SAVE_DURATION;
            instance->last_data = instance->state.rx.decode_data;
            // This branch skips LINEAR_RESET, the only other place these are
            // cleared, so the count drifted past 8 and resyncing from there cost two
            // more frames than the encoder sends
            instance->state.rx.decode_data = 0;
            instance->state.rx.decode_count_bit = 0;
          }
          break;
        }

        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short * 7) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = LINEAR_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = LINEAR_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = LINEAR_RESET;
        }
      } else {
        instance->state.rx.parser_step = LINEAR_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_linear_delta3_rx_t *instance = context;
  return subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_linear_delta3_rx_t *instance = context;

  uint32_t data = instance->state.frame.data & 0xFF;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%lX\r\n"
                         "DIP:" DIP_PATTERN "\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         data,
                         DATA_TO_DIP(data));
}

const subghz_codec_ops_t g_subghz_linear_delta3 = {
    .decoder_size = sizeof(subghz_linear_delta3_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 16,
    .repeat = 4,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
