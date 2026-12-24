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
// Upstream 4670a4cbe84a, lib/subghz/protocols/gate_tx.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_GATE_TX";

static const subghz_timing_t TIMING = {
    .te_short = 350,
    .te_long = 700,
    .te_delta = 100,
    .frame_bits = 24,
};

typedef enum {
  GATE_TX_RESET = 0,
  GATE_TX_FOUND_START_BIT,
  GATE_TX_SAVE_DURATION,
  GATE_TX_CHECK_DURATION,
} subghz_gate_tx_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 49);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);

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

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case GATE_TX_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 47) < TIMING.te_delta * 47)) {
        instance->rx.parser_step = GATE_TX_FOUND_START_BIT;
      }
      break;
    case GATE_TX_FOUND_START_BIT:
      if (level && (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
        // Found start bit
        instance->rx.parser_step = GATE_TX_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = GATE_TX_RESET;
      }
      break;
    case GATE_TX_SAVE_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_short * 10 + TIMING.te_delta)) {
          instance->rx.parser_step = GATE_TX_FOUND_START_BIT;
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          break;
        } else {
          instance->rx.te_last = duration;
          instance->rx.parser_step = GATE_TX_CHECK_DURATION;
        }
      }
      break;
    case GATE_TX_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = GATE_TX_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 3) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = GATE_TX_SAVE_DURATION;
        } else {
          instance->rx.parser_step = GATE_TX_RESET;
        }
      } else {
        instance->rx.parser_step = GATE_TX_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  uint32_t code_found_reverse = subghz_bits_reverse_key(instance->data, instance->data_count_bit);

  instance->serial = (code_found_reverse & 0xFF) << 12 | ((code_found_reverse >> 8) & 0xFF) << 4 |
                     ((code_found_reverse >> 20) & 0x0F);
  instance->btn = ((code_found_reverse >> 16) & 0x0F);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%06lX\r\n"
                         "Sn:%05lX  Btn:%X\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFF),
                         instance->frame.serial,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_gate_tx = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 52,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
