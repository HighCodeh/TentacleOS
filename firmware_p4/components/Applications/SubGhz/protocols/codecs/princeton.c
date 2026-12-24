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
// Upstream 4670a4cbe84a, lib/subghz/protocols/princeton.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_PRINCETON";

/*
 * Help
 * https://phreakerclub.com/447
 *
 */

#define PRINCETON_DEFAULT_GUARD 30 // GUARD_TIME = PRINCETON_DEFAULT_GUARD * TE
// Guard Time value should be between 15 -> 72 otherwise default value will be used

static const subghz_timing_t TIMING = {
    .te_short = 390,
    .te_long = 1170,
    .te_delta = 300,
    .frame_bits = 24,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t last_data;
  uint32_t guard_time;
} subghz_princeton_rx_t;

typedef struct {
  subghz_codec_state_t state;
  uint32_t guard_time;
} subghz_princeton_tx_t;

typedef enum {
  PRINCETON_RESET = 0,
  PRINCETON_SAVE_DURATION,
  PRINCETON_CHECK_DURATION,
} subghz_princeton_decoder_step_t;

static bool build_waveform(subghz_princeton_tx_t *instance) {
  instance->state.frame.btn = instance->state.frame.saved_button;

  // Reconstruction of the data
  // If we have 8bit button code move serial to left by 8 bits (and 4 if 4 bits)
  if (instance->state.frame.btn == 0x30 || instance->state.frame.btn == 0xC0) {
    instance->state.frame.data =
        ((uint64_t)instance->state.frame.serial << 8 | (uint64_t)instance->state.frame.btn);
  } else if (instance->state.frame.btn == 0xF3 || instance->state.frame.btn == 0xFC) {
    instance->state.frame.data =
        ((uint64_t)instance->state.frame.serial << 8 | (uint64_t)(instance->state.frame.btn & 0xF));
  } else {
    instance->state.frame.data =
        ((uint64_t)instance->state.frame.serial << 4 | (uint64_t)instance->state.frame.btn);
  }

  size_t index = 0;
  size_t size_upload = (instance->state.frame.data_count_bit * 2) + 2;
  if (size_upload > instance->state.tx.size_upload)
    return false;
  instance->state.tx.size_upload = size_upload;

  for (uint8_t i = instance->state.frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data, i - 1)) {
      instance->state.tx.upload[index++] =
          subghz_pulse_make(true, (uint32_t)instance->state.te * 3);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)instance->state.te);
    } else {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->state.te);
      instance->state.tx.upload[index++] =
          subghz_pulse_make(false, (uint32_t)instance->state.te * 3);
    }
  }

  instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)instance->state.te);

  instance->state.tx.upload[index++] =
      subghz_pulse_make(false, (uint32_t)instance->state.te * instance->guard_time);

  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  // Parse button modes for second encoding type (and serial is smaller)
  // Button code is 8bit and has fixed values of one of these
  // Exclude button code for each type from serial number before parsing
  if ((instance->data & 0xFF) == 0x30 || (instance->data & 0xFF) == 0xC0) {
    instance->serial = instance->data >> 8;
    instance->btn = instance->data & 0xFF;
  } else if ((instance->data & 0xFF) == 0x03 || (instance->data & 0xFF) == 0x0C) {
    // Fix for button code 0x03 and 0x0C having zero at the beggining
    instance->serial = instance->data >> 8;
    instance->btn = (instance->data & 0xFF) | 0xF0;
  } else {
    instance->serial = instance->data >> 4;
    instance->btn = instance->data & 0xF;
  }
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_princeton_tx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "TE", &instance->state.te, 1)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    if (!subghz_fields_read_uint32(fields, "Guard_time", (uint32_t *)&instance->guard_time, 1)) {
      instance->guard_time = PRINCETON_DEFAULT_GUARD;
    } else {
      // Guard Time value should be between 15 -> 72 otherwise default value will be used
      if ((instance->guard_time < 15) || (instance->guard_time > 72)) {
        instance->guard_time = PRINCETON_DEFAULT_GUARD;
      }
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    // Get button and serial before calling get_upload
    check_remote_controller(&instance->state.frame);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }
    instance->state.tx.is_running = true;
  } while (false);

  return ret;
}

static void reset(void *context) {
  subghz_princeton_rx_t *instance = context;
  instance->state.rx.parser_step = PRINCETON_RESET;
  instance->last_data = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_princeton_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case PRINCETON_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 36) < TIMING.te_delta * 36)) {
        instance->state.rx.parser_step = PRINCETON_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.te = 0;
        instance->guard_time = PRINCETON_DEFAULT_GUARD;
      }
      break;
    case PRINCETON_SAVE_DURATION:

      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.te += duration;
        instance->state.rx.parser_step = PRINCETON_CHECK_DURATION;
      }
      break;
    case PRINCETON_CHECK_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_long * 2)) {
          instance->state.rx.parser_step = PRINCETON_SAVE_DURATION;
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            if ((instance->last_data == instance->state.rx.decode_data) && instance->last_data) {
              instance->state.te /= (instance->state.rx.decode_count_bit * 4 + 1);

              instance->state.frame.data = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
              instance->guard_time = roundf((float)duration / instance->state.te);
              // Guard Time value should be between 15 -> 72 otherwise default value will be used
              if ((instance->guard_time < 15) || (instance->guard_time > 72)) {
                instance->guard_time = PRINCETON_DEFAULT_GUARD;
              }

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

        bool zero_match =
            (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3);
        bool one_match =
            (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta * 3) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta);
        if (zero_match && one_match) {
          /* Highboy local adaptation: overlapping windows must not always select zero.
           * Keep both original timing bounds and require at least 3:2 pulse contrast;
           * near-equal pulses remain ambiguous and reset the frame. */
          zero_match = (uint64_t)duration * 2 >= (uint64_t)instance->state.rx.te_last * 3;
          one_match = (uint64_t)instance->state.rx.te_last * 2 >= (uint64_t)duration * 3;
        }
        if (zero_match) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = PRINCETON_SAVE_DURATION;
        } else if (one_match) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = PRINCETON_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = PRINCETON_RESET;
        }
      } else {
        instance->state.rx.parser_step = PRINCETON_RESET;
      }
      break;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_princeton_rx_t *instance = context;
  esp_err_t ret = subghz_frame_save_te(context, fields);
  if ((ret == ESP_OK) &&
      !subghz_fields_write_uint32(fields, "Guard_time", &instance->guard_time, 1)) {
    ret = ESP_ERR_INVALID_ARG;
  }

  return ret;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_princeton_rx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "TE", &instance->state.te, 1)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "Guard_time", (uint32_t *)&instance->guard_time, 1)) {
      instance->guard_time = PRINCETON_DEFAULT_GUARD;
    } else {
      // Guard Time value should be between 15 -> 72 otherwise default value will be used
      if ((instance->guard_time < 15) || (instance->guard_time > 72)) {
        instance->guard_time = PRINCETON_DEFAULT_GUARD;
      }
    }
  } while (false);

  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_princeton_rx_t *instance = context;
  check_remote_controller(&instance->state.frame);
  uint32_t data_rev =
      subghz_bits_reverse_key(instance->state.frame.data, instance->state.frame.data_count_bit);

  if (instance->state.frame.btn == 0x30 || instance->state.frame.btn == 0xC0 ||
      instance->state.frame.btn == 0xF3 || instance->state.frame.btn == 0xFC) {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:0x%08lX\r\n"
                           "Yek:0x%08lX\r\n"
                           "Sn:0x%05lX Btn:%02X (8b)\r\n"
                           "Te:%luus  GT:Te*%lu\r\n",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           (uint32_t)(instance->state.frame.data & 0xFFFFFF),
                           data_rev,
                           instance->state.frame.serial,
                           (instance->state.frame.btn == 0xF3 || instance->state.frame.btn == 0xFC)
                               ? instance->state.frame.btn & 0xF
                               : instance->state.frame.btn,
                           instance->state.te,
                           instance->guard_time);
  } else {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:0x%08lX\r\n"
                           "Yek:0x%08lX\r\n"
                           "Sn:0x%05lX Btn:%01X (4b)\r\n"
                           "Te:%luus  GT:Te*%lu\r\n",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           (uint32_t)(instance->state.frame.data & 0xFFFFFF),
                           data_rev,
                           instance->state.frame.serial,
                           instance->state.frame.btn,
                           instance->state.te,
                           instance->guard_time);
  }
}

const subghz_codec_ops_t g_subghz_princeton = {
    .decoder_size = sizeof(subghz_princeton_rx_t),
    .encoder_size = sizeof(subghz_princeton_tx_t),
    .capacity = 52,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
