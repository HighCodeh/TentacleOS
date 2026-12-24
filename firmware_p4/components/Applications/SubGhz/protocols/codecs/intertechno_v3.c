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
// Upstream 4670a4cbe84a, lib/subghz/protocols/intertechno_v3.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_INTERTECHNO_V3";

#define CH_PATTERN "%c%c%c%c"
#define CNT_TO_CH(ch) \
  (ch & 0x8 ? '1' : '0'), (ch & 0x4 ? '1' : '0'), (ch & 0x2 ? '1' : '0'), (ch & 0x1 ? '1' : '0')

#define INTERTECHNO_V3_DIMMING_COUNT_BIT 36

static const subghz_timing_t TIMING = {
    .te_short = 275,
    .te_long = 1375,
    .te_delta = 150,
    .frame_bits = 32,
};

typedef enum {
  INTERTECHNO_V3_RESET = 0,
  INTERTECHNO_V3_START_SYNC,
  INTERTECHNO_V3_FOUND_SYNC,
  INTERTECHNO_V3_START_DURATION,
  INTERTECHNO_V3_SAVE_DURATION,
  INTERTECHNO_V3_CHECK_DURATION,
  INTERTECHNO_V3_END_DURATION,
} subghz_intertechno_v3_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 38);
  // Send sync
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 10);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if ((instance->frame.data_count_bit == INTERTECHNO_V3_DIMMING_COUNT_BIT) && (i == 9)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }
  instance->tx.size_upload = index;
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
    if ((instance->frame.data_count_bit != TIMING.frame_bits) &&
        (instance->frame.data_count_bit != INTERTECHNO_V3_DIMMING_COUNT_BIT)) {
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
    case INTERTECHNO_V3_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 37) < TIMING.te_delta * 15)) {
        instance->rx.parser_step = INTERTECHNO_V3_START_SYNC;
      }
      break;
    case INTERTECHNO_V3_START_SYNC:
      if (level && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->rx.parser_step = INTERTECHNO_V3_FOUND_SYNC;
      } else {
        instance->rx.parser_step = INTERTECHNO_V3_RESET;
      }
      break;

    case INTERTECHNO_V3_FOUND_SYNC:
      if (!level && (DURATION_DIFF(duration, TIMING.te_short * 10) < TIMING.te_delta * 3)) {
        instance->rx.parser_step = INTERTECHNO_V3_START_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = INTERTECHNO_V3_RESET;
      }
      break;

    case INTERTECHNO_V3_START_DURATION:
      if (level && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->rx.parser_step = INTERTECHNO_V3_SAVE_DURATION;
      } else {
        instance->rx.parser_step = INTERTECHNO_V3_RESET;
      }
      break;

    case INTERTECHNO_V3_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 11)) {
          instance->rx.parser_step = INTERTECHNO_V3_START_SYNC;
          if ((instance->rx.decode_count_bit == TIMING.frame_bits) ||
              (instance->rx.decode_count_bit == INTERTECHNO_V3_DIMMING_COUNT_BIT)) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          break;
        }
        instance->rx.te_last = duration;
        instance->rx.parser_step = INTERTECHNO_V3_CHECK_DURATION;
      } else {
        instance->rx.parser_step = INTERTECHNO_V3_RESET;
      }
      break;
    case INTERTECHNO_V3_CHECK_DURATION:
      if (level) {
        // Add 0 bit
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = INTERTECHNO_V3_END_DURATION;
        } else if (
            // Add 1 bit
            (DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 2) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = INTERTECHNO_V3_END_DURATION;
        } else if (
            // Add dimm_state
            (DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta * 2) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) &&
            (instance->rx.decode_count_bit == 27)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = INTERTECHNO_V3_END_DURATION;
        } else
          instance->rx.parser_step = INTERTECHNO_V3_RESET;
      } else {
        instance->rx.parser_step = INTERTECHNO_V3_RESET;
      }
      break;

    case INTERTECHNO_V3_END_DURATION:
      if (!level && ((DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) ||
                     (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2))) {
        instance->rx.parser_step = INTERTECHNO_V3_START_DURATION;
      } else {
        instance->rx.parser_step = INTERTECHNO_V3_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  /*
   *  A frame is either 32 or 36 bits:
   *
   *               _
   *   start bit: | |__________ (T,10T)
   *          _   _
   *   '0':  | |_| |_____  (T,T,T,5T)
   *          _       _
   *   '1':  | |_____| |_  (T,5T,T,T)
   *          _   _
   *   dimm: | |_| |_     (T,T,T,T)
   *
   *              _
   *   stop bit: | |____...____ (T,38T)
   *
   *  if frame 32 bits
   *                     SSSSSSSSSSSSSSSSSSSSSSSSSS all_ch  on/off  ~ch
   *  Key:0x3F86C59F  => 00111111100001101100010110   0       1     1111
   *
   *  if frame 36 bits
   *                     SSSSSSSSSSSSSSSSSSSSSSSSSS  all_ch dimm  ~ch   dimm_level
   *  Key:0x42D2E8856 => 01000010110100101110100010   0      X    0101  0110
   *
   */

  if (instance->data_count_bit == TIMING.frame_bits) {
    instance->serial = (instance->data >> 6) & 0x3FFFFFF;
    if ((instance->data >> 5) & 0x1) {
      instance->cnt = 1 << 5;
    } else {
      instance->cnt = (~instance->data & 0xF);
    }
    instance->btn = (instance->data >> 4) & 0x1;
  } else if (instance->data_count_bit == INTERTECHNO_V3_DIMMING_COUNT_BIT) {
    instance->serial = (instance->data >> 10) & 0x3FFFFFF;
    if ((instance->data >> 9) & 0x1) {
      instance->cnt = 1 << 5;
    } else {
      instance->cnt = (~(instance->data >> 4) & 0xF);
    }
    instance->btn = (instance->data) & 0xF;
  } else {
    instance->serial = 0;
    instance->cnt = 0;
    instance->btn = 0;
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
    if ((instance->frame.data_count_bit != TIMING.frame_bits) &&
        (instance->frame.data_count_bit != INTERTECHNO_V3_DIMMING_COUNT_BIT)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%.11s %db\r\n"
                         "Key:0x%08llX\r\n"
                         "Sn:%07lX\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         instance->frame.data,
                         instance->frame.serial);

  if (instance->frame.data_count_bit == TIMING.frame_bits) {
    if (instance->frame.cnt >> 5) {
      subghz_text_cat_printf(output, "Ch: All Btn:%s\r\n", (instance->frame.btn ? "On" : "Off"));
    } else {
      subghz_text_cat_printf(output,
                             "Ch:" CH_PATTERN " Btn:%s\r\n",
                             CNT_TO_CH(instance->frame.cnt),
                             (instance->frame.btn ? "On" : "Off"));
    }
  } else if (instance->frame.data_count_bit == INTERTECHNO_V3_DIMMING_COUNT_BIT) {
    subghz_text_cat_printf(output,
                           "Ch:" CH_PATTERN " Dimm:%d%%\r\n",
                           CNT_TO_CH(instance->frame.cnt),
                           (int)(6.67f * (float)instance->frame.btn));
  }
}

const subghz_codec_ops_t g_subghz_intertechno_v3 = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
