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
// Upstream 4670a4cbe84a, lib/subghz/protocols/hollarm.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HOLLARM";

static const subghz_timing_t TIMING = {
    .te_short = 200,
    .te_long = 1000,
    .te_delta = 200,
    .frame_bits = 42,
};

typedef enum {
  HOLLARM_RESET = 0,
  HOLLARM_SAVE_DURATION,
  HOLLARM_CHECK_DURATION,
} subghz_hollarm_decoder_step_t;

static void build_waveform(subghz_codec_state_t *instance) {
  instance->frame.btn = instance->frame.saved_button;

  uint64_t new_key = (instance->frame.data >> 12) << 12 | (instance->frame.btn << 8);

  uint8_t bytesum = ((new_key >> 32) & 0xFF) + ((new_key >> 24) & 0xFF) + ((new_key >> 16) & 0xFF) +
                    ((new_key >> 8) & 0xFF);

  instance->frame.data = (new_key | bytesum);

  size_t index = 0;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    // Read and prepare levels with 2 bit (was saved for better parsing) to the left offset to fit
    // with the original remote transmission
    if (SUBGHZ_BIT((instance->frame.data << 2), i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 12);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 8);
      }
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      if (i == 1) {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 12);
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
  }

  instance->tx.size_upload = index;
  return;
}

static void remote_controller(subghz_frame_t *instance) {
  instance->btn = (instance->data >> 8) & 0xF;
  instance->serial = (instance->data & 0xFFFFFFF0000) >> 16;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;

  // Hollarm Decoder
  // 09.2024 - @xMasterX (MMX)
  // Thanks @Skorpionm for support!

  // F0B93422FF = FF 8bit Sum
  // F0B93421FE = FE 8bit Sum
  // F0B9342401 = 01 8bit Sum
  // F0B9342805 = 05 8bit Sum

  // Serial (moved 2bit to right)    | Btn | 8b previous 4 bytes sum
  // 00001111000010111001001101000010 0010  11111111 btn = (0x2)
  // 00001111000010111001001101000010 0001  11111110 btn = (0x1)
  // 00001111000010111001001101000010 0100  00000001 btn = (0x4)
  // 00001111000010111001001101000010 1000  00000101 btn = (0x8)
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
    case HOLLARM_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 12) < TIMING.te_delta * 2)) {
        // Found GAP between parcels
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = HOLLARM_SAVE_DURATION;
      }
      break;
    case HOLLARM_SAVE_DURATION:
      // Save HIGH level timing for next step
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = HOLLARM_CHECK_DURATION;
      } else {
        instance->rx.parser_step = HOLLARM_RESET;
      }
      break;
    case HOLLARM_CHECK_DURATION:
      if (!level) {
        // Bit 0 is short 200us HIGH + long 1000us LOW timing
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = HOLLARM_SAVE_DURATION;
          // Bit 1 is short 200us HIGH + short x8 = 1600us LOW timing
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 8) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = HOLLARM_SAVE_DURATION;
        } else if (
            // End of the key
            DURATION_DIFF(duration, TIMING.te_short * 12) < TIMING.te_delta) {
          // When next GAP is found add bit 0 and do check for read finish
          // (we have 42 high level pulses, last or first one may be a stop/start bit but we will
          // parse it as zero)
          subghz_bits_add_bit(&instance->rx, 0);

          // If got 42 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            // Saving with 2bit to the right offset for proper parsing
            instance->frame.data = (instance->rx.decode_data >> 2);
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            uint8_t bytesum =
                ((instance->frame.data >> 32) & 0xFF) + ((instance->frame.data >> 24) & 0xFF) +
                ((instance->frame.data >> 16) & 0xFF) + ((instance->frame.data >> 8) & 0xFF);

            if (bytesum != (instance->frame.data & 0xFF)) {
              // Check if the key is valid by verifying the sum
              instance->frame.data = 0;
              instance->frame.data_count_bit = 0;
              instance->rx.decode_data = 0;
              instance->rx.decode_count_bit = 0;
              instance->rx.parser_step = HOLLARM_RESET;
              break;
            }
            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = HOLLARM_RESET;
        } else {
          instance->rx.parser_step = HOLLARM_RESET;
        }
      } else {
        instance->rx.parser_step = HOLLARM_RESET;
      }
      break;
  }
}

static const char *get_button_name(uint8_t btn) {
  const char *name_btn[16] = {"Unknown",
                              "Disarm", // B (2)
                              "Arm",    // A (1)
                              "0x3",
                              "Ringtone/Alarm", // C (3)
                              "0x5",
                              "0x6",
                              "0x7",
                              "Ring", // D (4)
                              "Settings mode",
                              "Exit settings",
                              "Vibro sens. setting",
                              "Not used\n(in settings)",
                              "Volume setting",
                              "0xE",
                              "0xF"};
  return btn <= 0xf ? name_btn[btn] : name_btn[0];
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  // Parse serial
  remote_controller(&instance->frame);
  // Get byte sum
  uint8_t bytesum = ((instance->frame.data >> 32) & 0xFF) + ((instance->frame.data >> 24) & 0xFF) +
                    ((instance->frame.data >> 16) & 0xFF) + ((instance->frame.data >> 8) & 0xFF);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%02lX%08lX\r\n"
                         "Serial: 0x%06lX  Sum: %02X\r\n"
                         "Btn: 0x%01X - %s\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data >> 32),
                         (uint32_t)instance->frame.data,
                         instance->frame.serial,
                         bytesum,
                         instance->frame.btn,
                         get_button_name(instance->frame.btn));
}

const subghz_codec_ops_t g_subghz_hollarm = {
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
