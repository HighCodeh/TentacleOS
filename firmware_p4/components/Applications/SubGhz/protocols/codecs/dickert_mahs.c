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
// Upstream 4670a4cbe84a, lib/subghz/protocols/dickert_mahs.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_DICKERT_MAHS";

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 100,
    .frame_bits = 36,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t tmp[2];
  uint8_t tmp_cnt;
} subghz_dickert_mahs_rx_t;

typedef enum {
  DICKERT_MAHS_RESET = 0,
  DICKERT_MAHS_INITIAL,
  DICKERT_MAHS_RECORDING,
} subghz_dickert_mahs_decoder_step_t;

static void tx_parse_buffer(subghz_dickert_mahs_rx_t *instance, subghz_text_t *output) {
  // We assume we have only decodes < 64 bit!
  uint64_t data = instance->state.frame.data;
  uint8_t bits[36] = {};

  // Convert uint64_t into bit array
  for (int i = 35; i >= 0; i--) {
    if (data & 1) {
      bits[i] = 1;
    }
    data >>= 1;
  }

  // Decode symbols
  subghz_text_t *code = subghz_text_alloc();
  for (size_t i = 0; i < 35; i += 2) {
    uint8_t dip = (bits[i] << 1) + bits[i + 1];
    //  PLUS  = 3, // 0b11
    //  ZERO  = 1, // 0b01
    //  MINUS = 0, // 0x00
    if (dip == 0x01) {
      subghz_text_cat(code, "0");
    } else if (dip == 0x00) {
      subghz_text_cat(code, "-");
    } else if (dip == 0x03) {
      subghz_text_cat(code, "+");
    } else {
      subghz_text_cat(code, "?");
    }
  }

  subghz_text_t *user_dips = subghz_text_alloc();
  subghz_text_t *fact_dips = subghz_text_alloc();
  subghz_text_set_n(user_dips, code, 0, 10);
  subghz_text_set_n(fact_dips, code, 10, 8);

  subghz_text_cat_printf(output,
                         "%s\r\n"
                         "User-Dips:\t%s\r\n"
                         "Fac-Code:\t%s\r\n",
                         instance->state.frame.protocol_name,
                         user_dips->text,
                         fact_dips->text);
}

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 112);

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

    // Allow for longer keys (<) instead of !=
    if ((instance->frame.data_count_bit < TIMING.frame_bits)) {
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
  subghz_dickert_mahs_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case DICKERT_MAHS_RESET:
      // Check if done
      if (instance->state.rx.decode_count_bit >= TIMING.frame_bits) {
        instance->state.frame.serial = 0x0;
        instance->state.frame.btn = 0x0;

        instance->state.frame.data = instance->state.rx.decode_data;
        instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

        subghz_codec_emit(&instance->state);

        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
      }

      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 50) < TIMING.te_delta * 70)) {
        // Found header DICKERT_MAHS 44k us
        instance->state.rx.parser_step = DICKERT_MAHS_INITIAL;
      }
      break;
    case DICKERT_MAHS_INITIAL:
      if (!level) {
        break;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        // Found start bit DICKERT_MAHS
        instance->state.rx.parser_step = DICKERT_MAHS_RECORDING;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
      } else {
        instance->state.rx.parser_step = DICKERT_MAHS_RESET;
      }
      break;
    case DICKERT_MAHS_RECORDING:
      if ((!level && instance->tmp_cnt == 0) || (level && instance->tmp_cnt == 1)) {
        instance->tmp[instance->tmp_cnt] = duration;

        instance->tmp_cnt++;

        if (instance->tmp_cnt == 2) {
          if (DURATION_DIFF(instance->tmp[0] + instance->tmp[1], 1200) < TIMING.te_delta) {
            if (DURATION_DIFF(instance->tmp[0], TIMING.te_long) < TIMING.te_delta) {
              subghz_bits_add_bit(&instance->state.rx, 1);
            } else if (DURATION_DIFF(instance->tmp[0], TIMING.te_short) < TIMING.te_delta) {
              subghz_bits_add_bit(&instance->state.rx, 0);
            }

            instance->tmp_cnt = 0;
          } else {
            instance->tmp_cnt = 0;
            instance->state.rx.parser_step = DICKERT_MAHS_RESET;
          }
        }
      } else {
        instance->tmp_cnt = 0;
        instance->state.rx.parser_step = DICKERT_MAHS_RESET;
      }

      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_dickert_mahs_rx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->state.frame, fields);
    if (ret != ESP_OK) {
      break;
    }

    // Allow for longer keys (<) instead of !=
    if ((instance->state.frame.data_count_bit < TIMING.frame_bits)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  tx_parse_buffer(context, output);
}

const subghz_codec_ops_t g_subghz_dickert_mahs = {
    .decoder_size = sizeof(subghz_dickert_mahs_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
