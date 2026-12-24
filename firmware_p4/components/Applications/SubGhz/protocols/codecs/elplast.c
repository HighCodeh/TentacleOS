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
// Upstream 4670a4cbe84a, lib/subghz/protocols/elplast.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_ELPLAST";

static const subghz_timing_t TIMING = {
    .te_short = 230,
    .te_long = 1550,
    .te_delta = 160,
    .frame_bits = 18,
};

typedef enum {
  ELPLAST_RESET = 0,
  ELPLAST_SAVE_DURATION,
  ELPLAST_CHECK_DURATION,
} subghz_elplast_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 8);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 8);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return true;
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  // Elplast/P-11B/3BK/E.C.A Decoder
  // 2025.09 - @xMasterX (MMX)

  // Key samples
  // 00110010110000001010 = 32C0A
  // 00110010110010000010 = 32C82

  switch (instance->rx.parser_step) {
    case ELPLAST_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 8) < TIMING.te_delta * 13)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = ELPLAST_SAVE_DURATION;
      }
      break;
    case ELPLAST_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = ELPLAST_CHECK_DURATION;
      } else {
        instance->rx.parser_step = ELPLAST_RESET;
      }
      break;
    case ELPLAST_CHECK_DURATION:
      if (!level) {
        // Bit 1 is long and short timing = 1550us HIGH (te_last) and 230us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = ELPLAST_SAVE_DURATION;
          // Bit 0 is short and long timing = 230us HIGH (te_last) and 1550us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = ELPLAST_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, TIMING.te_long * 8) < TIMING.te_delta * 13) {
          // Found next GAP and add bit 0 or 1 (only bit 0 was found on the remotes)
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          // If got 18 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = ELPLAST_RESET;
        } else {
          instance->rx.parser_step = ELPLAST_RESET;
        }
      } else {
        instance->rx.parser_step = ELPLAST_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);

  uint32_t code_found_reverse_lo = code_found_reverse & 0x000003ffffffffff;

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%05lX\r\n"
                         "Yek: 0x%05lX",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFF),
                         code_found_reverse_lo);
}

const subghz_codec_ops_t g_subghz_elplast = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 64,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
