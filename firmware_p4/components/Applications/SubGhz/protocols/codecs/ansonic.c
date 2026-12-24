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
// Upstream 4670a4cbe84a, lib/subghz/protocols/ansonic.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_ANSONIC";

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c%c"
#define CNT_TO_DIP(dip)                                                                   \
  (dip & 0x0800 ? '1' : '0'), (dip & 0x0400 ? '1' : '0'), (dip & 0x0200 ? '1' : '0'),     \
      (dip & 0x0100 ? '1' : '0'), (dip & 0x0080 ? '1' : '0'), (dip & 0x0040 ? '1' : '0'), \
      (dip & 0x0020 ? '1' : '0'), (dip & 0x0010 ? '1' : '0'), (dip & 0x0001 ? '1' : '0'), \
      (dip & 0x0008 ? '1' : '0')

static const subghz_timing_t TIMING = {
    .te_short = 555,
    .te_long = 1111,
    .te_delta = 120,
    .frame_bits = 12,
};

/* Tolerance on a whole bit period (te_short + te_long = 1666us). The per-pulse
 * windows above also fit an out-of-spec Nice FLO remote running ~610/1220us, so
 * gate the bit period too - it is the steadiest value in a frame (sd 14us, against
 * 20-23us for each half) and that remote's 1830us is 164us clear of 1666us.
 * +-110us rejects it and still allows a genuine remote ~6% of clock error.
 */
#define ANSONIC_TE_SUM_DELTA (110)

typedef enum {
  ANSONIC_RESET = 0,
  ANSONIC_FOUND_START_BIT,
  ANSONIC_SAVE_DURATION,
  ANSONIC_CHECK_DURATION,
} subghz_ansonic_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 35);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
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
    case ANSONIC_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 35) < TIMING.te_delta * 35)) {
        // Found header Ansonic
        instance->rx.parser_step = ANSONIC_FOUND_START_BIT;
      }
      break;
    case ANSONIC_FOUND_START_BIT:
      if (!level) {
        break;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        // Found start bit Ansonic
        instance->rx.parser_step = ANSONIC_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = ANSONIC_RESET;
      }
      break;
    case ANSONIC_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 4)) {
          instance->rx.parser_step = ANSONIC_FOUND_START_BIT;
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
        instance->rx.parser_step = ANSONIC_CHECK_DURATION;
      } else {
        instance->rx.parser_step = ANSONIC_RESET;
      }
      break;
    case ANSONIC_CHECK_DURATION:
      if (level) {
        // Reject anything whose bit rate is not Ansonic's, see ANSONIC_TE_SUM_DELTA
        if (DURATION_DIFF(instance->rx.te_last + duration, TIMING.te_short + TIMING.te_long) >=
            ANSONIC_TE_SUM_DELTA) {
          instance->rx.parser_step = ANSONIC_RESET;
          break;
        }
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = ANSONIC_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = ANSONIC_SAVE_DURATION;
        } else
          instance->rx.parser_step = ANSONIC_RESET;
      } else {
        instance->rx.parser_step = ANSONIC_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  /*
   *        12345678(10) k   9
   * AAA => 10101010 1   01  0
   *
   * 1...10 - DIP
   * k- KEY
   */
  instance->cnt = instance->data & 0xFFF;
  instance->btn = ((instance->data >> 1) & 0x3);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%03lX\r\n"
                         "Btn:%X\r\n"
                         "DIP:" DIP_PATTERN "\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.btn,
                         CNT_TO_DIP(instance->frame.cnt));
}

const subghz_codec_ops_t g_subghz_ansonic = {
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
