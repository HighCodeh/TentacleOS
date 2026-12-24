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
// Upstream 4670a4cbe84a, lib/subghz/protocols/hormann.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HORMANN";

// Sanity mask for the 44-bit frame: the leading preamble ones plus the two stop bits,
// checked as (data & PATTERN) == PATTERN. Only seven leading ones are required, not
// eight: there are HSM remotes whose eighth preamble bit (bit 36) is 0 and which are
// otherwise identical in framing, Te and bit count. The other six preamble bits and
// both stop bits still have to be set, so a frame stays pinned in 9 of its 44
// positions, behind a 12ms sync pulse and 44 clean PWM bits.
#define HORMANN_HSM_PATTERN 0xFE000000003

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1000,
    .te_delta = 200,
    .frame_bits = 44,
};

typedef enum {
  HORMANN_RESET = 0,
  HORMANN_FOUND_START_HEADER,
  HORMANN_FOUND_HEADER,
  HORMANN_FOUND_START_BIT,
  HORMANN_SAVE_DURATION,
  HORMANN_CHECK_DURATION,
} subghz_hormann_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2 + 2) * 20 + 1;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  for (size_t repeat = 0; repeat < 20; repeat++) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 24);
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);

    for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
      if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 24);

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!build_waveform(instance)) {
      instance->tx.front = 0; // reset position before start
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static bool rx_check_pattern(subghz_codec_state_t *instance) {
  return (instance->rx.decode_data & HORMANN_HSM_PATTERN) == HORMANN_HSM_PATTERN;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case HORMANN_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short * 24) < TIMING.te_delta * 24)) {
        instance->rx.parser_step = HORMANN_FOUND_START_BIT;
      }
      break;
    case HORMANN_FOUND_START_BIT:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->rx.parser_step = HORMANN_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = HORMANN_RESET;
      }
      break;
    case HORMANN_SAVE_DURATION:
      if (level) { // save interval
        if (duration >= (TIMING.te_short * 5) && rx_check_pattern(instance)) {
          instance->rx.parser_step = HORMANN_FOUND_START_BIT;
          if (instance->rx.decode_count_bit >= TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          break;
        }
        instance->rx.te_last = duration;
        instance->rx.parser_step = HORMANN_CHECK_DURATION;
      } else {
        instance->rx.parser_step = HORMANN_RESET;
      }
      break;
    case HORMANN_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = HORMANN_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = HORMANN_SAVE_DURATION;
        } else
          instance->rx.parser_step = HORMANN_RESET;
      } else {
        instance->rx.parser_step = HORMANN_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->btn = (instance->data >> 8) & 0xF;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s\r\n"
                         "%dbit\r\n"
                         "Key:0x%03lX%08lX\r\n"
                         "Btn:0x%01X\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data >> 32),
                         (uint32_t)instance->frame.data,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_hormann = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 1850,
    .repeat = 1,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
