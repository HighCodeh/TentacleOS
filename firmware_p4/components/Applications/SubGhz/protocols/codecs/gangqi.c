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
// Upstream 4670a4cbe84a, lib/subghz/protocols/gangqi.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_GANGQI";

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1200,
    .te_delta = 200,
    .frame_bits = 34,
};

typedef enum {
  GANG_QI_RESET = 0,
  GANG_QI_SAVE_DURATION,
  GANG_QI_CHECK_DURATION,
} subghz_gang_qi_decoder_step_t;

static void build_waveform(subghz_codec_state_t *instance) {
  instance->frame.btn = instance->frame.saved_button;

  uint16_t serial = (uint16_t)((instance->frame.data >> 18) & 0xFFFF);
  uint8_t const_and_button = (uint8_t)(0xD0 | instance->frame.btn);
  uint8_t serial_high = (uint8_t)(serial >> 8);
  uint8_t serial_low = (uint8_t)(serial & 0xFF);
  uint8_t bytesum = (uint8_t)(0xC8 - serial_high - serial_low - const_and_button);

  instance->frame.data =
      (instance->frame.data >> 14) << 14 | (instance->frame.btn << 10) | (bytesum << 2);

  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      if (i == 1) {
        instance->tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)TIMING.te_short * 4 + TIMING.te_delta);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)TIMING.te_short * 4 + TIMING.te_delta);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return;
}

static void remote_controller(subghz_frame_t *instance) {
  instance->btn = (instance->data >> 10) & 0xF;
  instance->serial = (instance->data & 0xFFFFF0000) >> 16;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;

  // GangQi Decoder
  // 09.2024 - @xMasterX (MMX) (last update - bytesum calculation at 02.2025)
  // Thanks @Skorpionm for support!
  // Thanks @Drone1950 and @mishamyte (who spent 2 weeks on this) for making this work properly

  // Example of correct bytesum calculation
  // 0xC8 - serial_high - serial_low - constant_and_button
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
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> (i * 8)) & 0xFF;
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
    case GANG_QI_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 2) < TIMING.te_delta * 3)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = GANG_QI_SAVE_DURATION;
      }
      break;
    case GANG_QI_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = GANG_QI_CHECK_DURATION;
      } else {
        instance->rx.parser_step = GANG_QI_RESET;
      }
      break;
    case GANG_QI_CHECK_DURATION:
      if (!level) {
        // Bit 0 is short and long timing
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = GANG_QI_SAVE_DURATION;
          // Bit 1 is long and short timing
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = GANG_QI_SAVE_DURATION;
        } else if (
            // End of the key
            (DURATION_DIFF(duration, TIMING.te_long * 2) < TIMING.te_delta * 3)) {
          // Found next GAP and add bit 0 or 1 (only bit 0 was found on the remotes)
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 0);
          }
          if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          // If got 34 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = GANG_QI_RESET;
        } else {
          instance->rx.parser_step = GANG_QI_RESET;
        }
      } else {
        instance->rx.parser_step = GANG_QI_RESET;
      }
      break;
  }
}

static const char *get_button_name(uint8_t btn) {
  const char *name_btn[16] = {"Unknown",
                              "Exit settings",
                              "Volume setting",
                              "0x3",
                              "Vibro sens. setting",
                              "Settings mode",
                              "Ringtone setting",
                              "Ring", // D
                              "0x8",
                              "0x9",
                              "0xA",
                              "Alarm", // C
                              "0xC",
                              "Arm",    // A
                              "Disarm", // B
                              "0xF"};
  return btn <= 0xf ? name_btn[btn] : name_btn[0];
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  // Parse serial
  remote_controller(&instance->frame);

  // Get byte sum
  uint16_t serial = (uint16_t)((instance->frame.data >> 18) & 0xFFFF);
  uint8_t const_and_button = (uint8_t)(0xD0 | instance->frame.btn);
  uint8_t serial_high = (uint8_t)(serial >> 8);
  uint8_t serial_low = (uint8_t)(serial & 0xFF);
  // Type 1 is what original remotes use, type 2 is "backdoor" sum that receiver accepts too
  uint8_t sum_type1 = (uint8_t)(0xC8 - serial_high - serial_low - const_and_button);
  uint8_t sum_type2 = (uint8_t)(0x02 + serial_high + serial_low + const_and_button);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%X%08lX\r\n"
                         "Serial: 0x%05lX\r\n"
                         "Sum: 0x%02X   Sum2: 0x%02X\r\n"
                         "Btn: 0x%01X - %s\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint8_t)(instance->frame.data >> 32),
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.serial,
                         sum_type1,
                         sum_type2,
                         instance->frame.btn,
                         get_button_name(instance->frame.btn));
}

const subghz_codec_ops_t g_subghz_gangqi = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
