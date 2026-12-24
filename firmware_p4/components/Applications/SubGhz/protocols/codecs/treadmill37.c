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
// Upstream 4670a4cbe84a, lib/subghz/protocols/treadmill37.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_TREADMILL37";

static const subghz_timing_t TIMING = {
    .te_short = 300,
    .te_long = 900,
    .te_delta = 150,
    .frame_bits = 37,
};

typedef enum {
  TREADMILL37_RESET = 0,
  TREADMILL37_SAVE_DURATION,
  TREADMILL37_CHECK_DURATION,
} subghz_treadmill37_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance);

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);
  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 20);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 20);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = instance->data >> 17;
  instance->cnt = (instance->data >> 1) & 0xFFFF;
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  // Treadmill37 (QH-433) Decoder
  // 2026 - @xMasterX (MMX)

  // Key samples
  //              serial                  button           stop
  // 1800001830 = 00011000000000000000000 0000110000011000 0
  // 180000061E = 00011000000000000000000 0000001100001111 0
  // 180000142C = 00011000000000000000000 0000101000010110 0
  // 1800000C24 = 00011000000000000000000 0000011000010010 0
  // 180001556C = 00011000000000000000000 1010101010110110 0
  // 180001334A = 00011000000000000000000 1001100110100101 0

  switch (instance->rx.parser_step) {
    case TREADMILL37_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 20) < TIMING.te_delta * 4)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = TREADMILL37_SAVE_DURATION;
      }
      break;
    case TREADMILL37_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = TREADMILL37_CHECK_DURATION;
      } else {
        instance->rx.parser_step = TREADMILL37_RESET;
      }
      break;
    case TREADMILL37_CHECK_DURATION:
      if (!level) {
        // Bit 0 is short and long timing = 300us HIGH (te_last) and 900us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = TREADMILL37_SAVE_DURATION;
          // Bit 1 is long and short timing = 900us HIGH (te_last) and 300us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = TREADMILL37_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, TIMING.te_short * 20) < TIMING.te_delta * 4) {
          // Found next GAP and add bit 0 or 1 (only bit 0 was found on the remotes)
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          // If got 37 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = TREADMILL37_RESET;
        } else {
          instance->rx.parser_step = TREADMILL37_RESET;
        }
      } else {
        instance->rx.parser_step = TREADMILL37_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);

  // for future use

  // //

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%08llX\r\n"
                         "Yek: 0x%08llX\r\n"
                         "Serial: 0x%06lX\r\n"
                         "Btn: %04lX",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint64_t)(instance->frame.data & 0xFFFFFFFFFF),
                         (code_found_reverse & 0xFFFFFFFFFF),
                         instance->frame.serial,
                         instance->frame.cnt);
}

const subghz_codec_ops_t g_subghz_treadmill37 = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
