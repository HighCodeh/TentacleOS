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
// Upstream 4670a4cbe84a, lib/subghz/protocols/ido.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_IDO";

static const subghz_timing_t TIMING = {
    .te_short = 450,
    .te_long = 1450,
    .te_delta = 150,
    .frame_bits = 48,
};

typedef enum {
  I_DO_RESET = 0,
  I_DO_FOUND_PREAMBULA,
  I_DO_SAVE_DURATION,
  I_DO_CHECK_DURATION,
} subghz_i_do_decoder_step_t;

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case I_DO_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short * 10) < TIMING.te_delta * 5)) {
        instance->rx.parser_step = I_DO_FOUND_PREAMBULA;
      }
      break;
    case I_DO_FOUND_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 10) < TIMING.te_delta * 5)) {
        instance->rx.parser_step = I_DO_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = I_DO_RESET;
      }
      break;
    case I_DO_SAVE_DURATION:
      if (level) {
        if (duration >= ((uint32_t)TIMING.te_short * 5 + TIMING.te_delta)) {
          instance->rx.parser_step = I_DO_FOUND_PREAMBULA;
          if (instance->rx.decode_count_bit >= TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          break;
        } else {
          instance->rx.te_last = duration;
          instance->rx.parser_step = I_DO_CHECK_DURATION;
        }
      } else {
        instance->rx.parser_step = I_DO_RESET;
      }
      break;
    case I_DO_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = I_DO_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta * 3) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = I_DO_SAVE_DURATION;
        } else {
          instance->rx.parser_step = I_DO_RESET;
        }
      } else {
        instance->rx.parser_step = I_DO_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  uint64_t code_found_reverse = subghz_bits_reverse_key(instance->data, instance->data_count_bit);
  uint32_t code_fix = code_found_reverse & 0xFFFFFF;

  instance->serial = code_fix & 0xFFFFF;
  instance->btn = (code_fix >> 20) & 0x0F;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);
  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);
  uint32_t code_fix = code_found_reverse & 0xFFFFFF;
  uint32_t code_hop = (code_found_reverse >> 24) & 0xFFFFFF;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Fix:%06lX \r\n"
                         "Hop:%06lX \r\n"
                         "Sn:%05lX Btn:%X\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data >> 32),
                         (uint32_t)instance->frame.data,
                         code_fix,
                         code_hop,
                         instance->frame.serial,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_ido = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
};
