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
// Upstream 4670a4cbe84a, lib/subghz/protocols/bett.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_BETT";

// protocol BERNER / ELKA / TEDSEN / TELETASTER

#define DIP_P 0b11 //(+)
#define DIP_O 0b10 //(0)
#define DIP_N 0b00 //(-)

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c"
#define SHOW_DIP_P(dip, check_dip)                       \
  ((((dip >> 0x8) >> 0x8) == check_dip) ? '*' : '_'),    \
      ((((dip >> 0xE) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xC) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xA) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x8) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x6) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x4) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x2) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x0) & 0x3) == check_dip) ? '*' : '_')

static const subghz_timing_t TIMING = {
    .te_short = 340,
    .te_long = 2000,
    .te_delta = 150,
    .frame_bits = 18,
};

typedef enum {
  BETT_RESET = 0,
  BETT_SAVE_DURATION,
  BETT_CHECK_DURATION,
} subghz_bett_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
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
        subghz_pulse_make(false, (uint32_t)TIMING.te_short + TIMING.te_long * 7);
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->tx.upload[index++] =
        subghz_pulse_make(false, (uint32_t)TIMING.te_long + TIMING.te_long * 7);
  }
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
    case BETT_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 44) < (TIMING.te_delta * 15))) {
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = BETT_CHECK_DURATION;
      }
      break;
    case BETT_SAVE_DURATION:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short * 44) < (TIMING.te_delta * 15)) {
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          } else {
            instance->rx.parser_step = BETT_RESET;
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          break;
        } else {
          if ((DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) ||
              (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
            instance->rx.parser_step = BETT_CHECK_DURATION;
          } else {
            instance->rx.parser_step = BETT_RESET;
          }
        }
      }
      break;
    case BETT_CHECK_DURATION:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = BETT_SAVE_DURATION;
        } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = BETT_SAVE_DURATION;
        } else {
          instance->rx.parser_step = BETT_RESET;
        }
      } else {
        instance->rx.parser_step = BETT_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  uint32_t data = (uint32_t)(instance->frame.data & 0x3FFFF);
  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%05lX\r\n"
                         "  +:   " DIP_PATTERN "\r\n"
                         "  o:   " DIP_PATTERN "\r\n"
                         "  -:   " DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         data,
                         SHOW_DIP_P(data, DIP_P),
                         SHOW_DIP_P(data, DIP_O),
                         SHOW_DIP_P(data, DIP_N));
}

const subghz_codec_ops_t g_subghz_bett = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 52,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
