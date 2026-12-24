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
// Upstream 4670a4cbe84a, lib/subghz/protocols/nice_flo.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_NICE_FLO";

static const subghz_timing_t TIMING = {
    .te_short = 700,
    .te_long = 1400,
    .te_delta = 250,
    .frame_bits = 12,
};

typedef enum {
  NICE_FLO_RESET = 0,
  NICE_FLO_FOUND_START_BIT,
  NICE_FLO_SAVE_DURATION,
  NICE_FLO_CHECK_DURATION,
} subghz_nice_flo_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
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

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if ((instance->frame.data_count_bit < TIMING.frame_bits) ||
        (instance->frame.data_count_bit > 2 * TIMING.frame_bits)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case NICE_FLO_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 36) < TIMING.te_delta * 29)) {
        // Found header Nice Flo (25200us +- 7250us)
        instance->rx.parser_step = NICE_FLO_FOUND_START_BIT;
      }
      break;
    case NICE_FLO_FOUND_START_BIT:
      if (!level) {
        break;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        // Found start bit Nice Flo
        instance->rx.parser_step = NICE_FLO_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = NICE_FLO_RESET;
      }
      break;
    case NICE_FLO_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 4)) {
          instance->rx.parser_step = NICE_FLO_FOUND_START_BIT;
          if (instance->rx.decode_count_bit >= TIMING.frame_bits) {
            instance->frame.serial = 0x0;
            instance->frame.btn = 0x0;

            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          break;
        }
        instance->rx.te_last = duration;
        instance->rx.parser_step = NICE_FLO_CHECK_DURATION;
      } else {
        instance->rx.parser_step = NICE_FLO_RESET;
      }
      break;
    case NICE_FLO_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = NICE_FLO_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = NICE_FLO_SAVE_DURATION;
        } else
          instance->rx.parser_step = NICE_FLO_RESET;
      } else {
        instance->rx.parser_step = NICE_FLO_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if ((instance->frame.data_count_bit < TIMING.frame_bits) ||
        (instance->frame.data_count_bit > 2 * TIMING.frame_bits)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  uint32_t code_found_lo = instance->frame.data & 0x00000000ffffffff;
  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);
  uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000ffffffff;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%06lX\r\n"
                         "Yek:0x%06lX\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         code_found_lo,
                         code_found_reverse_lo);
}

const subghz_codec_ops_t g_subghz_nice_flo = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 52,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
