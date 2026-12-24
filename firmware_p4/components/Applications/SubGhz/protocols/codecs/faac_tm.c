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
// Upstream 4670a4cbe84a, lib/subghz/protocols/faac_tm.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_FAAC_TM";

/* FAAC TM, 12 bit static code set by dip switches, AM, 433.92 and 868 MHz.
 * Frame: 35Te low gap, Te high start bit, then 12 bits sent as a low+high pair -
 * 1 = Te then 2Te, 0 = 2Te then Te. Te is nominally 400us and is measured per frame.
 */

#define FAAC_TM_HEADER_TE 35
#define FAAC_TM_TE_MIN    100
#define FAAC_TM_TE_MAX    1000

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c%c%c%c"
#define DATA_TO_DIP(dip)                                                               \
  (dip & 0x800 ? '1' : '0'), (dip & 0x400 ? '1' : '0'), (dip & 0x200 ? '1' : '0'),     \
      (dip & 0x100 ? '1' : '0'), (dip & 0x080 ? '1' : '0'), (dip & 0x040 ? '1' : '0'), \
      (dip & 0x020 ? '1' : '0'), (dip & 0x010 ? '1' : '0'), (dip & 0x008 ? '1' : '0'), \
      (dip & 0x004 ? '1' : '0'), (dip & 0x002 ? '1' : '0'), (dip & 0x001 ? '1' : '0')

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 120,
    .frame_bits = 12,
};

typedef enum {
  FAAC_TM_RESET = 0,
  FAAC_TM_FOUND_START_BIT,
  FAAC_TM_SAVE_DURATION,
  FAAC_TM_CHECK_DURATION,
} subghz_faac_tm_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, instance->te * FAAC_TM_HEADER_TE);

  instance->tx.upload[index++] = subghz_pulse_make(true, instance->te);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, instance->te);
      instance->tx.upload[index++] = subghz_pulse_make(true, instance->te * 2);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, instance->te * 2);
      instance->tx.upload[index++] = subghz_pulse_make(true, instance->te);
    }
  }
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    res = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (res != ESP_OK) {
      break;
    }
    // TE is optional, a file without a usable one is sent at the nominal rate
    uint32_t te = 0;
    instance->te = TIMING.te_short;
    if (subghz_fields_rewind(fields) && subghz_fields_read_uint32(fields, "TE", &te, 1) &&
        (te > FAAC_TM_TE_MIN) && (te < FAAC_TM_TE_MAX)) {
      instance->te = te;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!build_waveform(instance)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return res;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case FAAC_TM_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * FAAC_TM_HEADER_TE) <
                       TIMING.te_delta * FAAC_TM_HEADER_TE)) {
        // Found header
        instance->rx.parser_step = FAAC_TM_FOUND_START_BIT;
      }
      break;
    case FAAC_TM_FOUND_START_BIT:
      if (!level) {
        break;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        // Found start bit
        instance->rx.parser_step = FAAC_TM_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->te = duration;
      } else {
        instance->rx.parser_step = FAAC_TM_RESET;
      }
      break;
    case FAAC_TM_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 4)) {
          instance->rx.parser_step = FAAC_TM_FOUND_START_BIT;
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            // start bit plus 3 Te per bit
            instance->te /= (instance->rx.decode_count_bit * 3 + 1);

            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          break;
        }
        instance->rx.te_last = duration;
        instance->te += duration;
        instance->rx.parser_step = FAAC_TM_CHECK_DURATION;
      } else {
        instance->rx.parser_step = FAAC_TM_RESET;
      }
      break;
    case FAAC_TM_CHECK_DURATION:
      if (level) {
        instance->te += duration;
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = FAAC_TM_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = FAAC_TM_SAVE_DURATION;
        } else {
          instance->rx.parser_step = FAAC_TM_RESET;
        }
      } else {
        instance->rx.parser_step = FAAC_TM_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  return subghz_frame_load_te(context, fields, TIMING.frame_bits);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  uint32_t data = (uint32_t)(instance->frame.data & 0xFFF);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%03lX    Te:%luus\r\n"
                         // dips in the order they are sent
                         "DIP:" DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         data,
                         instance->te,
                         DATA_TO_DIP(data));
}

const subghz_codec_ops_t g_subghz_faac_tm = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 52,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save_te,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
