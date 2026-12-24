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
// Upstream 4670a4cbe84a, lib/subghz/protocols/feron.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_FERON";

static const subghz_timing_t TIMING = {
    .te_short = 350,
    .te_long = 750,
    .te_delta = 150,
    .frame_bits = 32,
};

typedef enum {
  FERON_RESET = 0,
  FERON_SAVE_DURATION,
  FERON_CHECK_DURATION,
} subghz_feron_decoder_step_t;

// Low byte is the inverted command byte
static void check_remote_controller(subghz_frame_t *instance);

static uint8_t checksum(uint64_t data) {
  return ((data >> 8) & 0xFF) ^ 0xFF;
}

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);
  instance->frame.data = (instance->frame.data & 0xFFFFFF00UL) | checksum(instance->frame.data);
  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        // Send 500/500 and gap if bit was last
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short + 150);
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short + 150);
        // Gap
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 6);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        // Send 500/500 and gap if bit was last
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short + 150);
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short + 150);
        // Gap
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 6);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = instance->data >> 16;
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  // Feron Decoder
  // 2025.04 - @xMasterX (MMX)

  // Key samples
  /*
  0110001100111000 1000010101111010 - ON
  0110001100111000 1000010001111011 - OFF

  0110001100111000 1000011001111001 - brightness up
  0110001100111000 1000011101111000 - brightness down

  0110001100111000 1000001001111101 - scroll mode command

  ------------------------------------------
  0110001100111000 0111000010001111 - R
  0110001100111000 0001101011100101 - B
  0110001100111000 0100000010111111 - G
  */

  switch (instance->rx.parser_step) {
    case FERON_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 6) < TIMING.te_delta * 4)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = FERON_SAVE_DURATION;
      }
      break;
    case FERON_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = FERON_CHECK_DURATION;
      } else {
        instance->rx.parser_step = FERON_RESET;
      }
      break;
    case FERON_CHECK_DURATION:
      if (!level) {
        // Bit 0 is short and long timing = 350us HIGH (te_last) and 750us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = FERON_SAVE_DURATION;
          // Bit 1 is long and short timing = 750us HIGH (te_last) and 350us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = FERON_SAVE_DURATION;
        } else if (
            // End of the key 500Low(we are here)/500High us
            DURATION_DIFF(duration, (uint16_t)(TIMING.te_short + (uint16_t)150)) <
            TIMING.te_delta) {
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          // If got 32 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits &&
              checksum(instance->rx.decode_data) == (instance->rx.decode_data & 0xFF)) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = FERON_RESET;
        } else {
          instance->rx.parser_step = FERON_RESET;
        }
      } else {
        instance->rx.parser_step = FERON_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%08lX\r\n"
                         "Serial: 0x%04lX\r\n"
                         "Command: 0x%04lX\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.serial,
                         (uint32_t)(instance->frame.data & 0xFFFF));
}

const subghz_codec_ops_t g_subghz_feron = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
