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
// Upstream 4670a4cbe84a, lib/subghz/protocols/x10.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_X10";

// @CodeAllNight - X10 Packet decoder...

// Do a Sub-GHz read at 310MHz, with 650KHz AM modulation.

// Pulses are as follows...
// + 9600 [16*te_short] ~ [te_delta*3]                            | 9025  [te_delta*7]
// - 4875 [8*te_short]  ~ [te_delta*3]                            | 4488  [te_delta*5]

// 32 bits of data (see below)...
// + 600 [te_short]                                               | 550
// - 600 [te_short] (for 0) or 1800 [te_long] (for 1)             | 550 (for 0)  or 1700 (for 1)
// [te_delta*2]

// + 600 [te_short]
// -43200 [72*te_short] ~ [te_delta*2]

// Data simplification of 32 bits can the thought of as:
//   first 8 bits are device id (technically first 4 bits sent are channel #).
//   second 8 bits are inverted from previous 8 bits.
//   next 8 bits are command.
//   last 8 bits are inverted from previous 8 bits.

// Format: SSSSXBXX ssssxbxx DBOQBXXX dboqbxxx
// S - The serial number (Channel) is encoded in the first four bits that were sent.
// x - Unused bits
// B - Bit 6 is set if the button should be button 9-16, instead of buttons 1-8.
// DQ - The 1st bit of byte 3 is 1 if DIMMER. (bit 4=0 for BRIGHT, bit 4=1 for DIM)
// B - The 2nd bit of byte 3 is the button number.
// Q - 3rd bit of byte 3 are 1 for OFF and 0 for ON (unless DIMMER).
// B - 4th and 5th bit of byte 3 is  the rest of the button number.

// Actual protocol can be found at http://kbase.x10.com/wiki/CM17A_Protocol

static const subghz_timing_t TIMING = {
    .te_short = 600,
    .te_long = 1800,
    .te_delta = 100,
    .frame_bits = 32,
};

typedef enum {
  X10_RESET = 0,
  X10_FOUND_PREAMBULA,
  X10_SAVE_DURATION,
  X10_CHECK_DURATION,
} subghz_x10_decoder_step_t;

static void reset(void *context) {
  subghz_codec_state_t *instance = context;
  instance->rx.decode_data = 0;
  instance->rx.decode_count_bit = 0;
  instance->rx.parser_step = X10_RESET;
}

static bool validate(void *context) {
  subghz_codec_state_t *instance = context;
  subghz_parser_t *decoder = &instance->rx;
  uint64_t data = decoder->decode_data;

  return decoder->decode_count_bit >= TIMING.frame_bits &&
         ((((data >> 24) ^ (data >> 16)) & 0xFF) == 0xFF) &&
         ((((data >> 8) ^ (data)) & 0xFF) == 0xFF);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case X10_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short * 16) < TIMING.te_delta * 7)) {
        instance->rx.parser_step = X10_FOUND_PREAMBULA;
      }
      break;
    case X10_FOUND_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 8) < TIMING.te_delta * 5)) {
        instance->rx.parser_step = X10_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        reset(context);
      }
      break;
    case X10_SAVE_DURATION:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->rx.parser_step = X10_RESET;
            if (validate(context)) {
              instance->frame.data = instance->rx.decode_data;
              instance->frame.data_count_bit = instance->rx.decode_count_bit;

              subghz_codec_emit(instance);
            }
            reset(context);
          } else {
            instance->rx.te_last = duration;
            instance->rx.parser_step = X10_CHECK_DURATION;
          }
        } else {
          reset(context);
        }
      } else {
        reset(context);
      }
      break;
    case X10_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = X10_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = X10_SAVE_DURATION;
        } else {
          reset(context);
        }
      } else {
        reset(context);
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = (instance->data & 0xF0000000) >> (24 + 4);
  instance->btn = (((instance->data & 0x07000000) >> 24) | ((instance->data & 0xF800) >> 8));
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t error = subghz_frame_read(&instance->frame, fields);
  // The legacy X10 formatter requires a complete key only for its nominal width.
  return instance->frame.data_count_bit == TIMING.frame_bits ? error : ESP_OK;
}

const char *CHANNEL_LETTERS = "MNOPCDABEFGHKLIJ";
static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  char code_channel = CHANNEL_LETTERS[(instance->frame.serial & 0x0F)];

  uint32_t code_button =
      1 + (((instance->frame.btn & 0x10) >> 4) | ((instance->frame.btn & 0x8) >> 2) |
           ((instance->frame.btn & 0x40) >> 4) | ((instance->frame.btn & 4) << 1));

  char *code_action = (instance->frame.btn & 0x20) == 0x20 ? "Off" : "On";
  if (instance->frame.btn == 0x98) {
    code_button = 0;
    code_action = "Dim";
  } else if (instance->frame.btn == 0x88) {
    code_button = 0;
    code_action = "Bright";
  }

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Channel:%c \r\n"
                         "Button:%ld %s\r\n\r\n"
                         "Key:%lX%08lX\r\n"
                         "Sn:%07lX Btn:%X\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         code_channel,
                         code_button,
                         code_action,
                         (uint32_t)(instance->frame.data >> 32),
                         (uint32_t)instance->frame.data,
                         instance->frame.serial,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_x10 = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
};
