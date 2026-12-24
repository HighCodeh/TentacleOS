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
// Upstream 4670a4cbe84a, lib/subghz/protocols/megacode.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_MEGACODE";

/*
 * Help
 * https://wiki.cuvoodoo.info/doku.php?id=megacode
 * https://wiki.cuvoodoo.info/lib/exe/fetch.php?media=megacode:megacode_1.pdf
 * https://fccid.io/EF4ACP00872/Test-Report/Megacode-2-112615.pdf
 * https://github.com/aaronsp777/megadecoder
 * https://github.com/rjmendez/Linear_keyfob
 * https://github.com/j07rdi/Linear_MegaCode_Garage_Remote
 *
 */

static const subghz_timing_t TIMING = {
    .te_short = 1000,
    .te_long = 1000,
    .te_delta = 200,
    .frame_bits = 24,
};

typedef struct {
  subghz_codec_state_t state;
  uint8_t last_bit;
} subghz_megacode_rx_t;

typedef enum {
  MEGA_CODE_RESET = 0,
  MEGA_CODE_FOUND_START_BIT,
  MEGA_CODE_SAVE_DURATION,
  MEGA_CODE_CHECK_DURATION,
} subghz_mega_code_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  uint8_t last_bit = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2);
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  /*
   * Due to the nature of the protocol
   *
   *  00000 1
   *  _____|-| = 1 becomes
   *
   *  00 1 000
   *  __|-|___ = 0 becomes
   *
   * it's easier for us to generate an upload backwards
   */

  size_t index = size_upload - 1;

  instance->tx.upload[index--] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  if (SUBGHZ_BIT(instance->frame.data, 0)) {
    last_bit = 1;
  } else {
    last_bit = 0;
  }

  for (uint8_t i = 1; i < instance->frame.data_count_bit; i++) {
    if (SUBGHZ_BIT(instance->frame.data, i)) {
      // if bit 1
      instance->tx.upload[index--] = subghz_pulse_make(
          false, last_bit ? (uint32_t)TIMING.te_short * 5 : (uint32_t)TIMING.te_short * 2);
      last_bit = 1;
    } else {
      // if bit 0
      instance->tx.upload[index--] = subghz_pulse_make(
          false, last_bit ? (uint32_t)TIMING.te_short * 8 : (uint32_t)TIMING.te_short * 5);
      last_bit = 0;
    }
    instance->tx.upload[index--] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  }

  if (SUBGHZ_BIT(instance->frame.data, 0)) {
    // if end bit 1
    instance->tx.upload[index] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 11);
  } else {
    // if end bit 1
    instance->tx.upload[index] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 14);
  }

  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_megacode_rx_t *instance = context;
  switch (instance->state.rx.parser_step) {
    case MEGA_CODE_RESET:
      if ((!level) &&
          (DURATION_DIFF(duration, TIMING.te_short * 13) < TIMING.te_delta * 17)) { // 10..16ms
        // Found header MegaCode
        instance->state.rx.parser_step = MEGA_CODE_FOUND_START_BIT;
      }
      break;
    case MEGA_CODE_FOUND_START_BIT:
      if (level && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        // Found start bit MegaCode
        instance->state.rx.parser_step = MEGA_CODE_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        subghz_bits_add_bit(&instance->state.rx, 1);
        instance->last_bit = 1;
      } else {
        instance->state.rx.parser_step = MEGA_CODE_RESET;
      }
      break;
    case MEGA_CODE_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 10)) {
          instance->state.rx.parser_step = MEGA_CODE_RESET;
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            subghz_codec_emit(&instance->state);
          }
          break;
        }

        if (!instance->last_bit) {
          instance->state.rx.te_last = duration - TIMING.te_short * 3;
        } else {
          instance->state.rx.te_last = duration;
        }
        instance->state.rx.parser_step = MEGA_CODE_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = MEGA_CODE_RESET;
      }
      break;
    case MEGA_CODE_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 5) <
             TIMING.te_delta * 5) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->last_bit = 1;
          instance->state.rx.parser_step = MEGA_CODE_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 2) <
                    TIMING.te_delta * 2) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->last_bit = 0;
          instance->state.rx.parser_step = MEGA_CODE_SAVE_DURATION;
        } else
          instance->state.rx.parser_step = MEGA_CODE_RESET;
      } else {
        instance->state.rx.parser_step = MEGA_CODE_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  /*
   * Short: 1000 µs
   * Long: 1000 µs
   * Gap: 11000 .. 14000 µs
   * A Linear Megacode transmission consists of 24 bit frames starting with
   * the most significant bit and ending with the least. Each of the 24 bit
   * frames is 6 milliseconds wide and always contains a single 1 millisecond
   * pulse. A frame with more than 1 pulse or a frame with no pulse is invalid
   * and a receiver should reset and begin watching for another start bit.
   * Start bit is always 1.
   *
   *
   * Example (I created with my own remote):
   * Remote “A” has the code “17316”, a Facility Code of “3”, and a single button.
   * Start bit (S) = 1
   * Facility Code 3 (F) = 0011
   * Remote Code (Key) 17316 = 43A4 = 0100001110100100
   * Button (Btn) 1 = 001
   *          S  F        Key         Btn
   * Result = 1|0011|0100001110100100|001
   *
   *  00000 1
   *  _____|-| = 1 becomes
   *
   *  00 1 000
   *  __|-|___ = 0 becomes
   *
   * The device needs to transmit with a 9000 µs gap between retransmissions:
   * 000001 001000 001000 000001 000001 001000 000001 001000 001000 001000 001000 000001
   * 000001 000001 001000 000001 001000 001000 000001 001000 001000 001000 001000 000001
   * wait 9000 µs
   * 000001 001000 001000 000001 000001 001000 000001 001000 001000 001000 001000 000001
   * 000001 000001 001000 000001 001000 001000 000001 001000 001000 001000 001000 000001
   *
   */
  if ((instance->data >> 23) == 1) {
    instance->serial = (instance->data >> 3) & 0xFFFF;
    instance->btn = instance->data & 0b111;
    instance->cnt = (instance->data >> 19) & 0b1111;
  } else {
    instance->serial = 0;
    instance->btn = 0;
    instance->cnt = 0;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_megacode_rx_t *instance = context;
  check_remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%06lX\r\n"
                         "Sn:0x%04lX - %lu\r\n"
                         "Facility:%lX Btn:%X\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)instance->state.frame.data,
                         instance->state.frame.serial,
                         instance->state.frame.serial,
                         instance->state.frame.cnt,
                         instance->state.frame.btn);
}

const subghz_codec_ops_t g_subghz_megacode = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_megacode_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 52,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
