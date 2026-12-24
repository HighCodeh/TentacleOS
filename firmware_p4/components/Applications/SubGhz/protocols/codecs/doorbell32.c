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
// Upstream 4670a4cbe84a, lib/subghz/protocols/doorbell32.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_DOORBELL32";

// Princeton style 1:3 PWM, but 32 bits and a 14*Te guard instead of 24 and 31*Te, so the
// Princeton decoder syncs on the guard and then drops the frame on the bit count. Te is
// measured from the signal and saved, it differs between units.
#define DOORBELL32_GUARD_TIME 14u

static const subghz_timing_t TIMING = {
    .te_short = 515,
    .te_long = 1545,
    .te_delta = 200,
    .frame_bits = 32,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t last_data;
} subghz_doorbell32_rx_t;

typedef enum {
  DOORBELL32_RESET = 0,
  DOORBELL32_SAVE_DURATION,
  DOORBELL32_CHECK_DURATION,
} subghz_doorbell32_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, instance->te * 3);
      instance->tx.upload[index++] = subghz_pulse_make(false, instance->te);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, instance->te);
      instance->tx.upload[index++] = subghz_pulse_make(false, instance->te * 3);
    }
  }
  // closing pulse, then the guard that separates the repeats
  instance->tx.upload[index++] = subghz_pulse_make(true, instance->te);
  instance->tx.upload[index++] = subghz_pulse_make(false, instance->te * DOORBELL32_GUARD_TIME);

  instance->tx.size_upload = index;
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK)
      break;

    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_read_uint32(fields, "TE", &instance->te, 1)) {
      instance->te = TIMING.te_short;
    }

    build_waveform(instance);
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_doorbell32_rx_t *instance = context;
  const subghz_timing_t *c = &TIMING;

  switch (instance->state.rx.parser_step) {
    case DOORBELL32_RESET:
      if ((!level) && (DURATION_DIFF(duration, c->te_short * DOORBELL32_GUARD_TIME) <
                       c->te_delta * DOORBELL32_GUARD_TIME / 2)) {
        instance->state.rx.parser_step = DOORBELL32_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.te = 0;
      }
      break;
    case DOORBELL32_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.te += duration;
        instance->state.rx.parser_step = DOORBELL32_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = DOORBELL32_RESET;
      }
      break;
    case DOORBELL32_CHECK_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)c->te_long * 2)) {
          // guard reached, the frame ends here
          if ((instance->state.rx.decode_count_bit == c->frame_bits) &&
              (instance->last_data == instance->state.rx.decode_data) && instance->last_data) {
            instance->state.te /= (instance->state.rx.decode_count_bit * 4 + 1);
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
            subghz_codec_emit(&instance->state);
          }
          instance->last_data = instance->state.rx.decode_data;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->state.te = 0;
          instance->state.rx.parser_step = DOORBELL32_SAVE_DURATION;
          break;
        }
        instance->state.te += duration;
        // Bit 0 is short HIGH (te_last) and long LOW, bit 1 is the other way round
        if ((DURATION_DIFF(instance->state.rx.te_last, c->te_short) < c->te_delta) &&
            (DURATION_DIFF(duration, c->te_long) < c->te_delta * 2)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = DOORBELL32_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, c->te_long) < c->te_delta * 2) &&
                   (DURATION_DIFF(duration, c->te_short) < c->te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = DOORBELL32_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = DOORBELL32_RESET;
        }
      } else {
        instance->state.rx.parser_step = DOORBELL32_RESET;
      }
      break;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  return subghz_frame_save_te(context, fields);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_doorbell32_rx_t *instance = context;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%08lX\r\n"
                         "Te:%luus  GT:Te*%u",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF),
                         instance->state.te,
                         DOORBELL32_GUARD_TIME);
}

const subghz_codec_ops_t g_subghz_doorbell32 = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_doorbell32_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 68,
    .repeat = 10,
    .feed = feed,
    .save = save,
    .describe = describe,
    .prepare = prepare,
};
