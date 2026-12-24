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
// Upstream 4670a4cbe84a, lib/subghz/protocols/keyfinder.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_KEYFINDER";

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 1200,
    .te_delta = 150,
    .frame_bits = 24,
};

typedef struct {
  subghz_codec_state_t state;
  uint8_t end_count;
} subghz_keyfinder_rx_t;

typedef enum {
  KEY_FINDER_RESET = 0,
  KEY_FINDER_SAVE_DURATION,
  KEY_FINDER_CHECK_DURATION,
  KEY_FINDER_FINISH,
} subghz_key_finder_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance);

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);
  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }
  // End bits (3 times then 1 more with gap 4k us)
  for (uint8_t i = 0; i < 3; i++) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
  }
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 10);

  instance->tx.size_upload = index;
  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = instance->data >> 4;
  instance->btn = instance->data & 0xF;
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_keyfinder_rx_t *instance = context;

  // KeyFinder Decoder
  // 2026.03 - @xMasterX (MMX)

  // Key samples

  // 433.92 MHz AM650
  //         Serial ID      Serial           ID
  // RED -    C396F E = 11000011100101101111 1110
  // PURPLE - C396F B = 11000011100101101111 1011
  // GREEN -  C396F D = 11000011100101101111 1101
  // BLUE -   C396F C = 11000011100101101111 1100

  switch (instance->state.rx.parser_step) {
    case KEY_FINDER_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 10) < TIMING.te_delta * 5)) {
        // Found GAP
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = KEY_FINDER_SAVE_DURATION;
      }
      break;
    case KEY_FINDER_SAVE_DURATION:
      if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
        if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          instance->end_count++;
          if (instance->end_count == 4) {
            instance->state.rx.parser_step = KEY_FINDER_FINISH;
            instance->end_count = 0;
          }
        } else if ((!level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          break;
        } else {
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->end_count = 0;
          instance->state.rx.parser_step = KEY_FINDER_RESET;
        }
        break;
      }

      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = KEY_FINDER_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = KEY_FINDER_RESET;
      }
      break;
    case KEY_FINDER_CHECK_DURATION:
      if (!level) {
        // Bit 1 is short and long timing = 400us HIGH (te_last) and 1200us LOW
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = KEY_FINDER_SAVE_DURATION;
          // Bit 0 is long and short timing = 1200us HIGH (te_last) and 400us LOW
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = KEY_FINDER_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = KEY_FINDER_RESET;
        }
      } else {
        instance->state.rx.parser_step = KEY_FINDER_RESET;
      }
      break;
    case KEY_FINDER_FINISH:
      // If got 24 bits key reading is finished
      if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
        instance->state.frame.data = instance->state.rx.decode_data;
        instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
        subghz_codec_emit(&instance->state);
      }
      instance->state.rx.decode_data = 0;
      instance->state.rx.decode_count_bit = 0;
      instance->end_count = 0;
      instance->state.rx.parser_step = KEY_FINDER_RESET;
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_keyfinder_rx_t *instance = context;

  check_remote_controller(&instance->state.frame);

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->state.frame.data, instance->state.frame.data_count_bit);

  // for future use

  // //

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%06lX\r\n"
                         "Yek: 0x%06lX\r\n"
                         "Serial: 0x%05lX\r\n"
                         "ID: 0x%0X",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFFFFF),
                         (uint32_t)(code_found_reverse & 0xFFFFFF),
                         instance->state.frame.serial,
                         instance->state.frame.btn);
}

const subghz_codec_ops_t g_subghz_keyfinder = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_keyfinder_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 60,
    .repeat = 5,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
