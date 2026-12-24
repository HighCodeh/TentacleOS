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
// Upstream 4670a4cbe84a, lib/subghz/protocols/revers_rb2.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_REVERS_RB2";

static const subghz_timing_t TIMING = {
    .te_short = 250,
    .te_long = 500,
    .te_delta = 160,
    .frame_bits = 64,
};

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
  uint16_t header_count;
} subghz_revers_rb2_rx_t;

typedef enum {
  REVERS_RB2_RESET = 0,
  REVERS_RB2_HEADER,
  REVERS_RB2_DECODER_DATA,
} subghz_revers_rb2_decoder_step_t;

static void remote_controller(subghz_frame_t *instance);

static subghz_pulse_t tx_add_duration_to_upload(subghz_manchester_encoder_result_t result) {
  subghz_pulse_t data = {.duration = 0, .level = 0};
  switch (result) {
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_LOW:
      data.duration = TIMING.te_short;
      data.level = false;
      break;
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_LONG_LOW:
      data.duration = TIMING.te_long;
      data.level = false;
      break;
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_LONG_HIGH:
      data.duration = TIMING.te_long;
      data.level = true;
      break;
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_HIGH:
      data.duration = TIMING.te_short;
      data.level = true;
      break;

    default:
      subghz_workspace_fault();
      break;
  }
  return subghz_pulse_make(data.level, data.duration);
}

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  remote_controller(&instance->frame);
  size_t index = 0;

  subghz_manchester_encoder_state_t enc_state;
  subghz_manchester_encoder_reset(&enc_state);
  subghz_manchester_encoder_result_t result;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (!subghz_manchester_encoder_advance(
            &enc_state, SUBGHZ_BIT(instance->frame.data, i - 1), &result)) {
      instance->tx.upload[index++] = tx_add_duration_to_upload(result);
      subghz_manchester_encoder_advance(
          &enc_state, SUBGHZ_BIT(instance->frame.data, i - 1), &result);
    }
    instance->tx.upload[index++] = tx_add_duration_to_upload(result);
  }
  instance->tx.upload[index] =
      tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));
  if (subghz_pulse_high(instance->tx.upload[index])) {
    index++;
  }
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)320);
  instance->tx.size_upload = index;

  return true;
}

static void remote_controller(subghz_frame_t *instance) {
  // Revers RB2 / RB2M Decoder
  // 02.2025 - @xMasterX (MMX)
  instance->serial = (((instance->data << 16) >> 16) >> 10);
}

static void reset(void *context) {
  subghz_revers_rb2_rx_t *instance = context;
  instance->state.rx.parser_step = REVERS_RB2_RESET;
  instance->header_count = 0;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static void rx_addbit(void *context, bool data) {
  subghz_revers_rb2_rx_t *instance = context;
  instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | data;
  instance->state.rx.decode_count_bit++;

  if (instance->state.rx.decode_count_bit >= 65) {
    instance->state.rx.decode_data = 0;
    instance->state.rx.decode_count_bit = 0;
    return;
  }

  if (instance->state.rx.decode_count_bit < TIMING.frame_bits) {
    return;
  }

  // Revers RB2 / RB2M Decoder
  // 02.2025 - @xMasterX (MMX)

  uint16_t preamble = (instance->state.rx.decode_data >> 48) & 0xFF;
  uint16_t stop_code = (instance->state.rx.decode_data & 0x3FF);

  if (preamble == 0xFF && stop_code == 0x200) {
    // Found header and stop code
    instance->state.frame.data = instance->state.rx.decode_data;
    instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

    subghz_codec_emit(&instance->state);

    instance->state.rx.decode_data = 0;
    instance->state.rx.decode_count_bit = 0;
    subghz_manchester_advance(instance->manchester_saved_state,
                              SUBGHZ_MANCHESTER_EVENT_RESET,
                              &instance->manchester_saved_state,
                              NULL);
  }
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_revers_rb2_rx_t *instance = context;
  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;

  switch (instance->state.rx.parser_step) {
    case REVERS_RB2_RESET:
      if ((!level) && (DURATION_DIFF(duration, 600) < TIMING.te_delta)) {
        instance->state.rx.parser_step = REVERS_RB2_HEADER;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_RESET,
                                  &instance->manchester_saved_state,
                                  NULL);
      }
      break;
    case REVERS_RB2_HEADER:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          if (instance->state.rx.te_last == 1) {
            instance->header_count++;
          }
          instance->state.rx.te_last = level;
        } else {
          instance->header_count = 0;
          instance->state.rx.te_last = 0;
          instance->state.rx.parser_step = REVERS_RB2_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          if (instance->state.rx.te_last == 0) {
            instance->header_count++;
          }
          instance->state.rx.te_last = level;
        } else {
          instance->header_count = 0;
          instance->state.rx.te_last = 0;
          instance->state.rx.parser_step = REVERS_RB2_RESET;
        }
      }

      if (instance->header_count == 4) {
        instance->header_count = 0;
        instance->state.rx.decode_data = 0xF;
        instance->state.rx.decode_count_bit = 4;
        instance->state.rx.parser_step = REVERS_RB2_DECODER_DATA;
      }
      break;
    case REVERS_RB2_DECODER_DATA:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
        } else {
          instance->state.rx.parser_step = REVERS_RB2_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = REVERS_RB2_RESET;
        }
      }
      if (event != SUBGHZ_MANCHESTER_EVENT_RESET) {
        bool data;
        bool data_ok = subghz_manchester_advance(
            instance->manchester_saved_state, event, &instance->manchester_saved_state, &data);

        if (data_ok) {
          rx_addbit(instance, data);
        }
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_revers_rb2_rx_t *instance = context;
  remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:%lX%08lX\r\n"
                         "Sn:0x%08lX \r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF),
                         instance->state.frame.serial);
}

const subghz_codec_ops_t g_subghz_revers_rb2 = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_revers_rb2_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .build = build_waveform,
};
