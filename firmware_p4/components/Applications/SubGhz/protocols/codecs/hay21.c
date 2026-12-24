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
// Upstream 4670a4cbe84a, lib/subghz/protocols/hay21.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HAY21";

static const subghz_timing_t TIMING = {
    .te_short = 300,
    .te_long = 700,
    .te_delta = 150,
    .frame_bits = 21,
};

typedef enum {
  HAY21_RESET = 0,
  HAY21_SAVE_DURATION,
  HAY21_CHECK_DURATION,
} subghz_hay21_decoder_step_t;

static void build_waveform(subghz_codec_state_t *instance) {
  instance->frame.btn = instance->frame.saved_button;

  // Counter increment

  if ((instance->frame.cnt + 1) > 0xF) {
    instance->frame.cnt = 0;
  } else {
    instance->frame.cnt += 1;
  }

  // Reconstruction of the data
  instance->frame.data = ((uint64_t)instance->frame.btn << 13 |
                          (uint64_t)instance->frame.serial << 5 | instance->frame.cnt << 1) |
                         0b1;

  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 6);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 6);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return;
}

static void remote_controller(subghz_frame_t *instance) {
  instance->btn = (instance->data >> 13) & 0xFF;
  instance->serial = (instance->data >> 5) & 0xFF;
  instance->cnt = (instance->data >> 1) & 0xF;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;

  // Hay21 Decoder
  // 09.2024 - @xMasterX (MMX)

  // Key samples (inverted)
  //              button   serial     CNT (goes lower since 0/1 are inverted)
  // 14A84A = 000 10100101 01000010 0101 0 (cnt 5)
  // 14A848 = 000 10100101 01000010 0100 0 (cnt 4)
  // 14A846 = 000 10100101 01000010 0011 0 (cnt 3)
  // 14A844 = 000 10100101 01000010 0010 0 (cnt 2)
  // 14A842 = 000 10100101 01000010 0001 0 (cnt 1)
  // 14A840 = 000 10100101 01000010 0000 0 (cnt 0)
  // 14A85E = 000 10100101 01000010 1111 0 (cnt F)
  // 14A85C = 000 10100101 01000010 1110 0 (cnt E)
  // 14A85A = 000 10100101 01000010 1101 0 (cnt D)
  // 14A858 = 000 10100101 01000010 1100 0 (cnt C)
  // 14A856 = 000 10100101 01000010 1011 0 (cnt B)
  //          0xA5 (Labeled as On/Off on the remote board)
  //          0x3C (Labeled as Mode on the remote board)
  //          0x42 (Serial)
  //                BTN   Serial   CNT
  // 078854 = 000 00111100 01000010 1010 0 (cnt A)
  // 078852 = 000 00111100 01000010 1001 0 (cnt 9)
  // 078850 = 000 00111100 01000010 1000 0 (cnt 8)
  // 07884E = 000 00111100 01000010 0111 0 (cnt 7)
  // Inverted back
  // 1877B9 = 000 11000011 10111101 1100 1
  // 1877BB = 000 11000011 10111101 1101 1
  // 1877BD = 000 11000011 10111101 1110 1
  // 0B57BF = 000 01011010 10111101 1111 1
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    remote_controller(&instance->frame);
    build_waveform(instance);

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case HAY21_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 6) < TIMING.te_delta * 3)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = HAY21_SAVE_DURATION;
      }
      break;
    case HAY21_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = HAY21_CHECK_DURATION;
      } else {
        instance->rx.parser_step = HAY21_RESET;
      }
      break;
    case HAY21_CHECK_DURATION:
      if (!level) {
        // Bit 1 is long + short timing
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = HAY21_SAVE_DURATION;
          // Bit 0 is short + long timing
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = HAY21_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, TIMING.te_long * 6) < TIMING.te_delta * 2) {
          // Found next GAP and add bit 0 or 1
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          // If got 21 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = HAY21_RESET;
        } else {
          instance->rx.parser_step = HAY21_RESET;
        }
      } else {
        instance->rx.parser_step = HAY21_RESET;
      }
      break;
  }
}

static const char *get_button_name(uint8_t btn) {
  const char *btn_name;
  switch (btn) {
    case 0x5A:
      btn_name = "On/Off";
      break;
    case 0xC3:
      btn_name = "Mode";
      break;
    case 0x88:
      btn_name = "Hold";
      break;
    default:
      btn_name = "Unknown";
      break;
  }
  return btn_name;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  // Parse serial, button, counter
  remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s - %dbit\r\n"
                         "Key:0x%06lX\r\n"
                         "Serial:0x%02X\r\n"
                         "Btn:0x%01X - %s\r\n"
                         "Cnt:%01X\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         (uint8_t)(instance->frame.serial & 0xFF),
                         instance->frame.btn,
                         get_button_name(instance->frame.btn),
                         (uint8_t)(instance->frame.cnt & 0xF));
}

const subghz_codec_ops_t g_subghz_hay21 = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 64,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
