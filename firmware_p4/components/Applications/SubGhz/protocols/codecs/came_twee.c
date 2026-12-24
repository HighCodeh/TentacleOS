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
// Upstream 4670a4cbe84a, lib/subghz/protocols/came_twee.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_CAME_TWEE";

/*
 * Help
 * https://phreakerclub.com/forum/showthread.php?t=635&highlight=came+twin
 *
 */

#define DIP_PATTERN "%c%c%c%c%c%c%c%c%c%c"
#define CNT_TO_DIP(dip)                                                                   \
  (dip & 0x0200 ? '1' : '0'), (dip & 0x0100 ? '1' : '0'), (dip & 0x0080 ? '1' : '0'),     \
      (dip & 0x0040 ? '1' : '0'), (dip & 0x0020 ? '1' : '0'), (dip & 0x0010 ? '1' : '0'), \
      (dip & 0x0008 ? '1' : '0'), (dip & 0x0004 ? '1' : '0'), (dip & 0x0002 ? '1' : '0'), \
      (dip & 0x0001 ? '1' : '0')

#define CAME_TWEE_FRAME_PREFIX      0x3FFF72UL
#define CAME_TWEE_FRAME_PREFIX_MASK 0x3FFFFFUL
#define CAME_TWEE_FRAME_PREFIX_SH   32

#define CAME_TWEE_PARCEL_COUNT 15U

static inline uint32_t magic_xor(uint8_t idx) {
  return 0x0E0E0E00UL + (uint32_t)idx * 0x0F0F0F11UL;
}

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1000,
    .te_delta = 250,
    .frame_bits = 54,
};

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
} subghz_came_twee_rx_t;

typedef enum {
  CAME_TWEE_RESET = 0,
  CAME_TWEE_DECODER_DATA,
} subghz_came_twee_decoder_step_t;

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

static void build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;

  subghz_manchester_encoder_state_t enc_state;
  subghz_manchester_encoder_reset(&enc_state);
  subghz_manchester_encoder_result_t result;

  uint64_t temp_parcel = 0x003FFF7200000000; // parcel mask

  for (int i = 14; i >= 0; i--) {
    temp_parcel =
        (temp_parcel & 0xFFFFFFFF00000000) | (instance->frame.serial ^ magic_xor((uint8_t)i));

    for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
      if (!subghz_manchester_encoder_advance(
              &enc_state, !SUBGHZ_BIT(temp_parcel, i - 1), &result)) {
        instance->tx.upload[index++] = tx_add_duration_to_upload(result);
        subghz_manchester_encoder_advance(&enc_state, !SUBGHZ_BIT(temp_parcel, i - 1), &result);
      }
      instance->tx.upload[index++] = tx_add_duration_to_upload(result);
    }
    instance->tx.upload[index] =
        tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));
    if (subghz_pulse_high(instance->tx.upload[index])) {
      index++;
    }
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 51);
  }
  instance->tx.size_upload = index;
}

static void remote_controller(subghz_frame_t *instance) {
  /*      Came Twee 54 bit, rolling code 15 parcels with
   *       a decreasing counter from 0xE to 0x0
   *       with originally coded dip switches on the console 10 bit code
   *
   *  0x003FFF72E04A6FEE
   *  0x003FFF72D17B5EDD
   *  0x003FFF72C2684DCC
   *  0x003FFF72B3193CBB
   *  0x003FFF72A40E2BAA
   *  0x003FFF72953F1A99
   *  0x003FFF72862C0988
   *  0x003FFF7277DDF877
   *  0x003FFF7268C2E766
   *  0x003FFF7259F3D655
   *  0x003FFF724AE0C544
   *  0x003FFF723B91B433
   *  0x003FFF722C86A322
   *  0x003FFF721DB79211
   *  0x003FFF720EA48100
   *
   *   decryption
   * the last 32 bits, do XOR by the desired number, divide the result by 4,
   * convert the first 16 bits of the resulting 32-bit number to bin and do
   * bit-by-bit mirroring, adding up to 10 bits
   *
   * Example
   * Step 1. 0x003FFF721DB79211        => 0x1DB79211
   * Step 4. 0x1DB79211 xor 0x1D1D1D11 => 0x00AA8F00
   * Step 4. 0x00AA8F00 / 4            => 0x002AA3C0
   * Step 5. 0x002AA3C0                => 0x002A
   * Step 6. 0x002A    bin             => b101010
   * Step 7. b101010                   => b0101010000
   * Step 8. b0101010000               => (Dip) Off ON Off ON Off ON Off Off Off Off
   */

  uint8_t cnt_parcel = (uint8_t)(instance->data & 0xF);
  uint32_t data = (uint32_t)(instance->data & 0x0FFFFFFFF);

  // The parcel counter only ever runs 0xE..0x0, so there are 15 valid parcels.
  // A noisy 54 bit frame or a hand-edited key can still carry 0xF here - clamp to
  // preserve the existing handling of this unsupported parcel counter.
  if (cnt_parcel >= CAME_TWEE_PARCEL_COUNT) {
    cnt_parcel = CAME_TWEE_PARCEL_COUNT - 1;
  }

  data = (data ^ magic_xor(cnt_parcel));
  instance->serial = data;
  data /= 4;
  instance->btn = (data >> 4) & 0x0F;
  data >>= 16;
  data = (uint16_t)subghz_bits_reverse_key(data, 16);
  instance->cnt = data >> 6;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    res = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (res != ESP_OK) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    remote_controller(&instance->frame);
    build_waveform(instance);
    instance->tx.front = 0; // reset position before start
    instance->tx.is_running = true;
  } while (false);

  return res;
}

static void reset(void *context) {
  subghz_came_twee_rx_t *instance = context;
  instance->state.rx.parser_step = CAME_TWEE_RESET;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_came_twee_rx_t *instance = context;
  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;
  switch (instance->state.rx.parser_step) {
    case CAME_TWEE_RESET:
      if ((!level) && ((DURATION_DIFF(duration, TIMING.te_long * 51) < TIMING.te_delta * 20) ||
                       (DURATION_DIFF(duration, TIMING.te_long * 12) < TIMING.te_delta * 10))) {
        // Found header CAME
        // Original TWEE uses 51k us delay
        // TOP44FGN uses 12k us delay
        instance->state.rx.parser_step = CAME_TWEE_DECODER_DATA;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_LONG_LOW,
                                  &instance->manchester_saved_state,
                                  NULL);
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_LONG_HIGH,
                                  &instance->manchester_saved_state,
                                  NULL);
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_SHORT_LOW,
                                  &instance->manchester_saved_state,
                                  NULL);
      }
      break;
    case CAME_TWEE_DECODER_DATA:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
        } else if (duration >= ((uint32_t)TIMING.te_long * 2 + TIMING.te_delta)) {
          if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) &&
              (((instance->state.rx.decode_data >> CAME_TWEE_FRAME_PREFIX_SH) &
                CAME_TWEE_FRAME_PREFIX_MASK) == CAME_TWEE_FRAME_PREFIX)) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_LONG_LOW,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_LONG_HIGH,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_SHORT_LOW,
                                    &instance->manchester_saved_state,
                                    NULL);
        } else {
          instance->state.rx.parser_step = CAME_TWEE_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = CAME_TWEE_RESET;
        }
      }
      if (event != SUBGHZ_MANCHESTER_EVENT_RESET) {
        bool data;
        bool data_ok = subghz_manchester_advance(
            instance->manchester_saved_state, event, &instance->manchester_saved_state, &data);

        if (data_ok) {
          instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | !data;
          instance->state.rx.decode_count_bit++;
        }
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_came_twee_rx_t *instance = context;
  remote_controller(&instance->state.frame);
  uint32_t code_found_hi = instance->state.frame.data >> 32;
  uint32_t code_found_lo = instance->state.frame.data & 0x00000000ffffffff;

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Btn:%X\r\n"
                         "DIP:" DIP_PATTERN "\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         code_found_hi,
                         code_found_lo,
                         instance->state.frame.btn,
                         CNT_TO_DIP(instance->state.frame.cnt));
}

const subghz_codec_ops_t g_subghz_came_twee = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_came_twee_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 1536,
    .repeat = 1,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
