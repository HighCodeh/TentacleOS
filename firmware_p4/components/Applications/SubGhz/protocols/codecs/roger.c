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
// Upstream 4670a4cbe84a, lib/subghz/protocols/roger.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_ROGER";

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1000,
    .te_delta = 270,
    .frame_bits = 28,
};

typedef enum {
  ROGER_RESET = 0,
  ROGER_SAVE_DURATION,
  ROGER_CHECK_DURATION,
} subghz_roger_decoder_step_t;

static void build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;

  uint8_t btn = instance->frame.btn;

  if (instance->frame.saved_button == 0)
    instance->frame.saved_button = btn;

  btn = instance->frame.saved_button;

  // For "End" values 23 and 20 - transmit correct ending used for their buttons
  if ((instance->frame.data & 0xFF) == instance->frame.btn) {
    instance->frame.data = (uint64_t)instance->frame.serial << 12 | ((uint64_t)btn << 8) | btn;
  } else if (((instance->frame.data & 0xFF) == 0x23) && btn == 0x1) {
    instance->frame.data = (uint64_t)instance->frame.serial << 12 | ((uint64_t)btn << 8) | 0x20;
  } else if (((instance->frame.data & 0xFF) == 0x20) && btn == 0x2) {
    instance->frame.data = (uint64_t)instance->frame.serial << 12 | ((uint64_t)btn << 8) | 0x23;
  }

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 19);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 19);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return;
}

static void check_remote_controller(subghz_frame_t *instance) {
  // Roger Decoder
  // 2025.07 - @xMasterX (MMX)

  // Key samples
  // 0010001111111001 0001 00100000 // S/N: 0x23F9 Btn: 0x1 End: 0x20
  // 0010001111111001 0010 00100011 // S/N: 0x23F9 Btn: 0x2 End: 0x23
  // 0101011001010110 0001 00000001 // S/N: 0x5656 Btn: 0x1 End: 0x01
  // 0101011001010110 0010 00000010 // S/N: 0x5656 Btn: 0x2 End: 0x02
  // 0000110111111110 0001 00000001 // S/N: 0x0DFE Btn: 0x1 End: 0x01
  // 0000110111111110 0100 00000100 // S/N: 0x0DFE Btn: 0x4 End: 0x04
  // 0000110111111110 0010 00000010 // S/N: 0x0DFE Btn: 0x2 End: 0x02
  // 0000110111111110 1000 00001000 // S/N: 0x0DFE Btn: 0x8 End: 0x08

  instance->serial = instance->data >> 12;
  instance->btn = (instance->data >> 8) & 0xF;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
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

    check_remote_controller(&instance->frame);
    build_waveform(instance);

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
    case ROGER_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 19) < TIMING.te_delta * 5)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = ROGER_SAVE_DURATION;
      }
      break;
    case ROGER_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = ROGER_CHECK_DURATION;
      } else {
        instance->rx.parser_step = ROGER_RESET;
      }
      break;
    case ROGER_CHECK_DURATION:
      if (!level) {
        // Bit 1 is long and short timing = 1000us HIGH (te_last) and 500us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = ROGER_SAVE_DURATION;
          // Bit 0 is short and long timing = 500us HIGH (te_last) and 1000us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = ROGER_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, TIMING.te_short * 19) < TIMING.te_delta * 5) {
          // Found next GAP and add bit 1 or 0
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          // If got full 28 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = ROGER_RESET;
        } else {
          instance->rx.parser_step = ROGER_RESET;
        }
      } else {
        instance->rx.parser_step = ROGER_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%07lX\r\n"
                         "Serial: 0x%04lX\r\n"
                         "End: 0x%02lX\r\n"
                         "Btn: %01X",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data & 0xFFFFFFF),
                         instance->frame.serial,
                         (uint32_t)(instance->frame.data & 0xFF),
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_roger = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
