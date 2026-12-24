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
// Upstream 4670a4cbe84a, lib/subghz/protocols/holtek_ht12x.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HOLTEK_TH12X";

/*
 * Help
 * https://www.holtek.com/webapi/116711/HT12A_Ev130.pdf
 *
 */

#define DIP_PATTERN "%c%c%c%c%c%c%c%c"
#define CNT_TO_DIP(dip)                                                                   \
  (dip & 0x0080 ? '0' : '1'), (dip & 0x0040 ? '0' : '1'), (dip & 0x0020 ? '0' : '1'),     \
      (dip & 0x0010 ? '0' : '1'), (dip & 0x0008 ? '0' : '1'), (dip & 0x0004 ? '0' : '1'), \
      (dip & 0x0002 ? '0' : '1'), (dip & 0x0001 ? '0' : '1')

static const subghz_timing_t TIMING = {
    .te_short = 320,
    .te_long = 640,
    .te_delta = 200,
    .frame_bits = 12,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t last_data;
} subghz_holtek_th12x_rx_t;

typedef enum {
  HOLTEK_HT12_X_RESET = 0,
  HOLTEK_HT12_X_FOUND_START_BIT,
  HOLTEK_HT12_X_SAVE_DURATION,
  HOLTEK_HT12_X_CHECK_DURATION,
} subghz_holtek_ht12_x_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te * 36);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te * 2);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te * 2);
    }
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
  subghz_holtek_th12x_rx_t *instance = context;
  instance->state.rx.parser_step = HOLTEK_HT12_X_RESET;
  instance->last_data = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_holtek_th12x_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case HOLTEK_HT12_X_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 28) < TIMING.te_delta * 20)) {
        // 18720 us old max value
        // 12960 us corrected max value

        instance->state.rx.parser_step = HOLTEK_HT12_X_FOUND_START_BIT;
      }
      break;
    case HOLTEK_HT12_X_FOUND_START_BIT:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        // Found StartBit
        instance->state.rx.parser_step = HOLTEK_HT12_X_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.te = duration;
      } else {
        instance->state.rx.parser_step = HOLTEK_HT12_X_RESET;
      }
      break;
    case HOLTEK_HT12_X_SAVE_DURATION:

      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_short * 10 + TIMING.te_delta)) {
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            if ((instance->last_data == instance->state.rx.decode_data) && instance->last_data) {
              instance->state.te /= (instance->state.rx.decode_count_bit * 3 + 1);

              instance->state.frame.data = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

              subghz_codec_emit(&instance->state);
            }
            instance->last_data = instance->state.rx.decode_data;
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->state.te = 0;
          instance->state.rx.parser_step = HOLTEK_HT12_X_FOUND_START_BIT;
          break;
        } else {
          instance->state.rx.te_last = duration;
          instance->state.te += duration;
          instance->state.rx.parser_step = HOLTEK_HT12_X_CHECK_DURATION;
        }
      } else {
        instance->state.rx.parser_step = HOLTEK_HT12_X_RESET;
      }
      break;
    case HOLTEK_HT12_X_CHECK_DURATION:
      if (level) {
        instance->state.te += duration;
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta * 2) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = HOLTEK_HT12_X_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = HOLTEK_HT12_X_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = HOLTEK_HT12_X_RESET;
        }
      } else {
        instance->state.rx.parser_step = HOLTEK_HT12_X_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->btn = instance->data & 0x0F;
  instance->cnt = (instance->data >> 4) & 0xFF;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  return subghz_frame_load_te(context, fields, TIMING.frame_bits);
}

static void event_serialize(uint8_t event, subghz_text_t *output) {
  subghz_text_cat_printf(output,
                         "%s%s%s%s\r\n",
                         (((event >> 3) & 0x1) == 0x0 ? "B1 " : ""),
                         (((event >> 2) & 0x1) == 0x0 ? "B2 " : ""),
                         (((event >> 1) & 0x1) == 0x0 ? "B3 " : ""),
                         (((event >> 0) & 0x1) == 0x0 ? "B4 " : ""));
}

static void describe(void *context, subghz_text_t *output) {
  subghz_holtek_th12x_rx_t *instance = context;
  check_remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%03lX\r\n"
                         "Btn: ",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFF));
  event_serialize(instance->state.frame.btn, output);
  subghz_text_cat_printf(output,
                         "DIP:" DIP_PATTERN "\r\n"
                         "Te:%luus\r\n",
                         CNT_TO_DIP(instance->state.frame.cnt),
                         instance->state.te);
}

const subghz_codec_ops_t g_subghz_holtek_th12x = {
    .decoder_size = sizeof(subghz_holtek_th12x_rx_t),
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
