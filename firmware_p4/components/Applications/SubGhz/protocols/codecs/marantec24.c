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
// Upstream 4670a4cbe84a, lib/subghz/protocols/marantec24.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_MARANTEC24";

static const subghz_timing_t TIMING = {
    .te_short = 800,
    .te_long = 1600,
    .te_delta = 200,
    .frame_bits = 24,
};

// The gap between frames, emitted by the encoder and looked for by the decoder, and the tolerance
// the decoder allows around it
#define MARANTEC24_GAP_DURATION ((uint32_t)TIMING.te_long * 9 + TIMING.te_short)
#define MARANTEC24_GAP_DELTA    (TIMING.te_delta * 4)

typedef enum {
  MARANTEC24_RESET = 0,
  MARANTEC24_SAVE_DURATION,
  MARANTEC24_CHECK_DURATION,
} subghz_marantec24_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance);

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);
  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, MARANTEC24_GAP_DURATION);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 2);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, MARANTEC24_GAP_DURATION);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);
      }
    }
  }

  instance->tx.size_upload = index;
  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  instance->serial = instance->data >> 4;
  instance->btn = instance->data & 0xF;
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  // Marantec24 Decoder
  // 2024 - @xMasterX (MMX)

  // 2025 update - The protocol is not real marantec,
  // it comes from chinese remote that pretends to be replica of original marantec, actually it was
  // a cloner which had some thing written on it, which is uknown, but since its pretentding to be
  // marantec, it was decided to keep the name of the protocol as marantec24 (24 bits)

  // Key samples
  // 101011000000010111001000 = AC05C8
  // 101011000000010111000100 = AC05C4
  // 101011000000010111001100 = AC05CC
  // 101011000000010111000000 = AC05C0

  switch (instance->rx.parser_step) {
    case MARANTEC24_RESET:
      // This window used to be centred on te_long * 9, putting MARANTEC24_GAP_DURATION exactly
      // MARANTEC24_GAP_DELTA away; DURATION_DIFF compares with '<', so a frame the Flipper
      // sends itself was rejected. Captured remotes decoded only by falling short of it - the
      // ones that decode in marantec24_raw.sub run 15118-15188 us, clearing it by 12 us at
      // worst. Re-centring gives up the old low half, where nothing was ever measured.
      if ((!level) && (DURATION_DIFF(duration, MARANTEC24_GAP_DURATION) < MARANTEC24_GAP_DELTA)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = MARANTEC24_SAVE_DURATION;
      }
      break;
    case MARANTEC24_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = MARANTEC24_CHECK_DURATION;
      } else {
        instance->rx.parser_step = MARANTEC24_RESET;
      }
      break;
    case MARANTEC24_CHECK_DURATION:
      if (!level) {
        // Bit 0 is long and short x2 timing = 1600us HIGH (te_last) and 2400us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = MARANTEC24_SAVE_DURATION;
          // Bit 1 is short and long x2 timing = 800us HIGH (te_last) and 3200us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long * 2) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = MARANTEC24_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, MARANTEC24_GAP_DURATION) < MARANTEC24_GAP_DELTA) {
          // Found next GAP and add bit 0 or 1 (only bit 0 was found on the remotes)
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          // If got 24 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = MARANTEC24_RESET;
        } else {
          instance->rx.parser_step = MARANTEC24_RESET;
        }
      } else {
        instance->rx.parser_step = MARANTEC24_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%06lX\r\n"
                         "Serial: 0x%05lX\r\n"
                         "Btn: %01X",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFF),
                         instance->frame.serial,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_marantec24 = {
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
