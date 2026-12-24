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
// Upstream 4670a4cbe84a, lib/subghz/protocols/legrand.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_LEGRAND";

static const subghz_timing_t TIMING = {
    .te_short = 375,
    .te_long = 1125,
    .te_delta = 150,
    .frame_bits = 18,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t last_data;
} subghz_legrand_rx_t;

typedef enum {
  LEGRAND_RESET = 0,
  LEGRAND_FIRST_BIT,
  LEGRAND_SAVE_DURATION,
  LEGRAND_CHECK_DURATION,
} subghz_legrand_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t size_upload = (instance->frame.data_count_bit * 2) + 1;
  if (size_upload != instance->tx.size_upload) {
    return false;
  }

  size_t index = 0;

  // Send sync
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te * 16);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te * 3);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->te * 3);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->te);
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
    // optional parameter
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
  subghz_legrand_rx_t *instance = context;
  instance->state.rx.parser_step = LEGRAND_RESET;
  instance->last_data = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_legrand_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case LEGRAND_RESET:
      if (!level && DURATION_DIFF(duration, TIMING.te_short * 16) < TIMING.te_delta * 8) {
        instance->state.rx.parser_step = LEGRAND_FIRST_BIT;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.te = 0;
      }
      break;
    case LEGRAND_FIRST_BIT:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.te += duration * 4; // long low that is part of sync, then short high
        }

        if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.te += duration / 3 * 4; // short low that is part of sync, then long high
        }

        if (instance->state.rx.decode_count_bit > 0) {
          // advance to the next step if either short or long is found
          instance->state.rx.parser_step = LEGRAND_SAVE_DURATION;
          break;
        }
      }

      instance->state.rx.parser_step = LEGRAND_RESET;
      break;
    case LEGRAND_SAVE_DURATION:
      if (!level) {
        instance->state.rx.te_last = duration;
        instance->state.te += duration;
        instance->state.rx.parser_step = LEGRAND_CHECK_DURATION;
        break;
      }

      instance->state.rx.parser_step = LEGRAND_RESET;
      break;
    case LEGRAND_CHECK_DURATION:
      if (level) {
        uint8_t found = 0;

        if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta * 3 &&
            DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          found = 1;
          subghz_bits_add_bit(&instance->state.rx, 0);
        }

        if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta &&
            DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3) {
          found = 1;
          subghz_bits_add_bit(&instance->state.rx, 1);
        }

        if (found) {
          instance->state.te += duration;

          if (instance->state.rx.decode_count_bit < TIMING.frame_bits) {
            instance->state.rx.parser_step = LEGRAND_SAVE_DURATION;
            break;
          }

          // enough bits for a packet found, save it only if there was a previous packet
          // with the same data
          if (instance->last_data && (instance->last_data == instance->state.rx.decode_data)) {
            instance->state.te /= instance->state.rx.decode_count_bit * 4;

            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            subghz_codec_emit(&instance->state);
          }
          instance->last_data = instance->state.rx.decode_data;
          // fallthrough to reset, the next bit is expected to be a sync
          // it also takes care of resetting the decoder state
        }
      }

      instance->state.rx.parser_step = LEGRAND_RESET;
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  return subghz_frame_load_te(context, fields, TIMING.frame_bits);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_legrand_rx_t *instance = context;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%05lX\r\n"
                         "Te:%luus\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFFFFF),
                         instance->state.te);
}

const subghz_codec_ops_t g_subghz_legrand = {
    .decoder_size = sizeof(subghz_legrand_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = TIMING.frame_bits * 2 + 1,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save_te,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
