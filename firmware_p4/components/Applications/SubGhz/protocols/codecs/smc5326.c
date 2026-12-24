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
// Upstream 4670a4cbe84a, lib/subghz/protocols/smc5326.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_SMC5326";

/*
 * Help
 * https://datasheetspdf.com/pdf-file/532079/Aslic/AX5326-4/1
 *
 */

#define DIP_P 0b11 //(+)
#define DIP_O 0b10 //(0)
#define DIP_N 0b00 //(-)

#define DIP_PATTERN "%c%c%c%c%c%c%c%c"
#define SHOW_DIP_P(dip, check_dip)                       \
  ((((dip >> 0xE) & 0x3) == check_dip) ? '*' : '_'),     \
      ((((dip >> 0xC) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0xA) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x8) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x6) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x4) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x2) & 0x3) == check_dip) ? '*' : '_'), \
      ((((dip >> 0x0) & 0x3) == check_dip) ? '*' : '_')

static const subghz_timing_t TIMING = {
    .te_short = 300,
    .te_long = 900,
    .te_delta = 200,
    .frame_bits = 25,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t last_data;
} subghz_smc5326_rx_t;

typedef enum {
  SMC5326_RESET = 0,
  SMC5326_SAVE_DURATION,
  SMC5326_CHECK_DURATION,
} subghz_smc5326_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te * 3);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te * 3);
    }
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te);

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te * 25);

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
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "TE", &instance->te, 1)) {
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

static void reset(void *context) {
  subghz_smc5326_rx_t *instance = context;
  instance->state.rx.parser_step = SMC5326_RESET;
  instance->last_data = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_smc5326_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case SMC5326_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 24) < TIMING.te_delta * 12)) {
        instance->state.rx.parser_step = SMC5326_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.te = 0;
      }
      break;
    case SMC5326_SAVE_DURATION:

      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.te += duration;
        instance->state.rx.parser_step = SMC5326_CHECK_DURATION;
      }
      break;
    case SMC5326_CHECK_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_long * 2)) {
          instance->state.rx.parser_step = SMC5326_SAVE_DURATION;
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            if ((instance->last_data == instance->state.rx.decode_data) && instance->last_data) {
              instance->state.te /= (instance->state.rx.decode_count_bit * 4 + 1);

              instance->state.frame.data = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

              subghz_codec_emit(&instance->state);
            }
            instance->last_data = instance->state.rx.decode_data;
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->state.te = 0;
          break;
        }

        instance->state.te += duration;

        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = SMC5326_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) <
                    TIMING.te_delta * 3) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = SMC5326_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = SMC5326_RESET;
        }
      } else {
        instance->state.rx.parser_step = SMC5326_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  return subghz_frame_load_te(context, fields, TIMING.frame_bits);
}

static void get_event_serialize(uint8_t event, subghz_text_t *output) {
  subghz_text_cat_printf(output,
                         "%s%s%s%s\r\n",
                         (((event >> 6) & 0x3) == 0x3 ? "B1 " : ""),
                         (((event >> 4) & 0x3) == 0x3 ? "B2 " : ""),
                         (((event >> 2) & 0x3) == 0x3 ? "B3 " : ""),
                         (((event >> 0) & 0x3) == 0x3 ? "B4 " : ""));
}

static void describe(void *context, subghz_text_t *output) {
  subghz_smc5326_rx_t *instance = context;
  uint32_t data = (uint32_t)((instance->state.frame.data >> 9) & 0xFFFF);

  subghz_text_cat_printf(output,
                         "%s %ubit\r\n"
                         "Key:%07lX         Te:%luus\r\n"
                         "  +:   " DIP_PATTERN "\r\n"
                         "  o:   " DIP_PATTERN "    ",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0x1FFFFFF),
                         instance->state.te,
                         SHOW_DIP_P(data, DIP_P),
                         SHOW_DIP_P(data, DIP_O));
  get_event_serialize(instance->state.frame.data >> 1, output);
  subghz_text_cat_printf(output, "  -:   " DIP_PATTERN "\r\n", SHOW_DIP_P(data, DIP_N));
}

const subghz_codec_ops_t g_subghz_smc5326 = {
    .decoder_size = sizeof(subghz_smc5326_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save_te,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
