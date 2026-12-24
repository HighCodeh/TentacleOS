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
// Upstream 4670a4cbe84a, lib/subghz/protocols/nero_sketch.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_NERO_SKETCH";

static const subghz_timing_t TIMING = {
    .te_short = 330,
    .te_long = 660,
    .te_delta = 150,
    .frame_bits = 40,
};

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;
} subghz_nero_sketch_rx_t;

typedef enum {
  NERO_SKETCH_RESET = 0,
  NERO_SKETCH_CHECK_PREAMBULA,
  NERO_SKETCH_SAVE_DURATION,
  NERO_SKETCH_CHECK_DURATION,
} subghz_nero_sketch_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  size_t size_upload = 47 * 2 + 2 + (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  for (uint8_t i = 0; i < 47; i++) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 4);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);

  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_nero_sketch_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case NERO_SKETCH_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->state.rx.parser_step = NERO_SKETCH_CHECK_PREAMBULA;
        instance->state.rx.te_last = duration;
        instance->header_count = 0;
      }
      break;
    case NERO_SKETCH_CHECK_PREAMBULA:
      if (level) {
        if ((DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) ||
            (DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta)) {
          instance->state.rx.te_last = duration;
        } else {
          instance->state.rx.parser_step = NERO_SKETCH_RESET;
        }
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) {
          // Found header
          instance->header_count++;
          break;
        } else if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 4) <
                   TIMING.te_delta) {
          // Found start bit
          if (instance->header_count > 40) {
            instance->state.rx.parser_step = NERO_SKETCH_SAVE_DURATION;
            instance->state.rx.decode_data = 0;
            instance->state.rx.decode_count_bit = 0;
          } else {
            instance->state.rx.parser_step = NERO_SKETCH_RESET;
          }
        } else {
          instance->state.rx.parser_step = NERO_SKETCH_RESET;
        }
      } else {
        instance->state.rx.parser_step = NERO_SKETCH_RESET;
      }
      break;
    case NERO_SKETCH_SAVE_DURATION:
      if (level) {
        if (duration >= (TIMING.te_short * 2 + TIMING.te_delta * 2)) {
          // Found stop bit
          instance->state.rx.parser_step = NERO_SKETCH_RESET;
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          break;
        } else {
          instance->state.rx.te_last = duration;
          instance->state.rx.parser_step = NERO_SKETCH_CHECK_DURATION;
        }
      } else {
        instance->state.rx.parser_step = NERO_SKETCH_RESET;
      }
      break;
    case NERO_SKETCH_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = NERO_SKETCH_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = NERO_SKETCH_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = NERO_SKETCH_RESET;
        }
      } else {
        instance->state.rx.parser_step = NERO_SKETCH_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_nero_sketch_rx_t *instance = context;

  uint32_t code_found_hi = instance->state.frame.data >> 32;
  uint32_t code_found_lo = instance->state.frame.data & 0x00000000ffffffff;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->state.frame.data, instance->state.frame.data_count_bit);

  uint32_t code_found_reverse_hi = code_found_reverse >> 32;
  uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000ffffffff;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Yek:0x%lX%08lX\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         code_found_hi,
                         code_found_lo,
                         code_found_reverse_hi,
                         code_found_reverse_lo);
}

const subghz_codec_ops_t g_subghz_nero_sketch = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_nero_sketch_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
