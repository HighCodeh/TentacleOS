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
// Upstream 4670a4cbe84a, lib/subghz/protocols/proteco.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_PROTECO";

/*
 * Proteco MOVER gate remotes (Italy), 433.92 MHz AM650, 24 bit fixed code.
 * https://github.com/flipperdevices/flipperzero-firmware/issues/2345
 *
 * Same line coding as CAME, but at Te ~440us instead of 320us, so the CAME decoder
 * accepts the guard and start bit and then rejects every long pulse:
 *   guard  : LOW  20.5*Te (~9.0ms)
 *   start  : HIGH Te
 *   bit 1  : LOW 2*Te, HIGH Te
 *   bit 0  : LOW Te,   HIGH 2*Te
 * MSB first, frame repeated while the button is held, low 2 bits are the button.
 */

/* The guard is measured against the frame's own Te rather than a fixed us window: it is
 * 20.4-20.6 Te on the fob and comes from the same oscillator, so this both admits a remote
 * off clock and keeps out a foreign 24 bit frame that merely happens to sit near 9 ms.
 * In half Te, because the fob's gap is not a whole number of them. */
#define PROTECO_GUARD_TE_X2     41u
#define PROTECO_GUARD_TE_X2_MIN 37u
#define PROTECO_GUARD_TE_X2_MAX 45u

/* Low 2 bits of the key, reported as buttons 1..4 so that 0 keeps its "no button seen yet"
 * meaning on the remote. A, B and C are a TX3; the fourth code is unverified. */
#define PROTECO_BTN_MASK 0x3u
static const uint8_t subghz_protocol_proteco_btn[4] = {0x2, 0x3, 0x1, 0x4};
static const uint8_t subghz_protocol_proteco_btn_raw[5] = {0x0, 0x2, 0x0, 0x1, 0x3};

static const subghz_timing_t TIMING = {
    .te_short = 440,
    .te_long = 880,
    .te_delta = 150,
    .frame_bits = 24,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t guard; // the LOW that opened the frame
} subghz_proteco_rx_t;

typedef enum {
  PROTECO_RESET = 0,
  PROTECO_FOUND_START_BIT,
  PROTECO_SAVE_DURATION,
  PROTECO_CHECK_DURATION,
} subghz_proteco_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;
  const subghz_timing_t *c = &TIMING;
  size_t index = 0;

  uint8_t btn = instance->frame.saved_button;

  if ((btn >= 1) && (btn <= 4)) {
    instance->frame.data =
        (instance->frame.data & ~(uint64_t)PROTECO_BTN_MASK) | subghz_protocol_proteco_btn_raw[btn];
  }

  instance->tx.upload[index++] = subghz_pulse_make(false, c->te_short * PROTECO_GUARD_TE_X2 / 2);
  instance->tx.upload[index++] = subghz_pulse_make(true, c->te_short);
  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, c->te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, c->te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, c->te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, c->te_long);
    }
  }
  instance->tx.size_upload = index;
  return true;
}

static bool guard_ok(subghz_proteco_rx_t *instance) {
  // start bit plus 3 Te per bit
  uint32_t te = instance->state.te / (instance->state.rx.decode_count_bit * 3 + 1);
  return (instance->guard >= te * PROTECO_GUARD_TE_X2_MIN / 2) &&
         (instance->guard <= te * PROTECO_GUARD_TE_X2_MAX / 2);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_proteco_rx_t *instance = context;
  const subghz_timing_t *c = &TIMING;

  switch (instance->state.rx.parser_step) {
    case PROTECO_RESET:
      if ((!level) && (duration >= c->te_short * 4)) {
        instance->guard = duration;
        instance->state.rx.parser_step = PROTECO_FOUND_START_BIT;
      }
      break;
    case PROTECO_FOUND_START_BIT:
      if (level && (DURATION_DIFF(duration, c->te_short) < c->te_delta)) {
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.te = duration;
        instance->state.rx.parser_step = PROTECO_SAVE_DURATION;
      } else {
        instance->state.rx.parser_step = PROTECO_RESET;
      }
      break;
    case PROTECO_SAVE_DURATION:
      if (level) {
        instance->state.rx.parser_step = PROTECO_RESET;
        break;
      }
      if (duration >= c->te_short * 4) {
        // this gap ends the frame and is the next frame's guard
        if ((instance->state.rx.decode_count_bit == c->frame_bits) && guard_ok(instance)) {
          instance->state.frame.data = instance->state.rx.decode_data;
          instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
          subghz_codec_emit(&instance->state);
        }
        instance->guard = duration;
        instance->state.rx.parser_step = PROTECO_FOUND_START_BIT;
        break;
      }
      instance->state.rx.te_last = duration;
      instance->state.te += duration;
      instance->state.rx.parser_step = PROTECO_CHECK_DURATION;
      break;
    case PROTECO_CHECK_DURATION:
      if (level && (DURATION_DIFF(instance->state.rx.te_last, c->te_short) < c->te_delta) &&
          (DURATION_DIFF(duration, c->te_long) < c->te_delta)) {
        subghz_bits_add_bit(&instance->state.rx, 0);
        instance->state.te += duration;
        instance->state.rx.parser_step = PROTECO_SAVE_DURATION;
      } else if (level && (DURATION_DIFF(instance->state.rx.te_last, c->te_long) < c->te_delta) &&
                 (DURATION_DIFF(duration, c->te_short) < c->te_delta)) {
        subghz_bits_add_bit(&instance->state.rx, 1);
        instance->state.te += duration;
        instance->state.rx.parser_step = PROTECO_SAVE_DURATION;
      } else {
        instance->state.rx.parser_step = PROTECO_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_proteco_rx_t *instance = context;

  instance->state.frame.serial = (uint32_t)(instance->state.frame.data >> 2) & 0x3FFFFF;
  instance->state.frame.btn =
      subghz_protocol_proteco_btn[instance->state.frame.data & PROTECO_BTN_MASK];

  if (instance->state.frame.saved_button == 0)
    instance->state.frame.saved_button = instance->state.frame.btn;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%06lX\r\n"
                         "Sn:0x%06lX  Btn:%X\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFFFFF),
                         instance->state.frame.serial,
                         instance->state.frame.btn);
}

const subghz_codec_ops_t g_subghz_proteco = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_proteco_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 50,
    .repeat = 10,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
