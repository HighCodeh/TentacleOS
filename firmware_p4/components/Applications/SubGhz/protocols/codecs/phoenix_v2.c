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
// Upstream 4670a4cbe84a, lib/subghz/protocols/phoenix_v2.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_PHOENIX_V2";

static const subghz_timing_t TIMING = {
    .te_short = 427,
    .te_long = 853,
    .te_delta = 100,
    .frame_bits = 52,
};

typedef enum {
  PHOENIX_V2_RESET = 0,
  PHOENIX_V2_FOUND_START_BIT,
  PHOENIX_V2_SAVE_DURATION,
  PHOENIX_V2_CHECK_DURATION,
} subghz_phoenix_v2_decoder_step_t;

static uint8_t s_v2_phoenix_counter_mode = 0;

// Pre define functions

static void check_remote_controller(subghz_frame_t *instance);

static uint16_t encrypt_counter(uint64_t full_key, uint16_t counter);

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  uint8_t btn = instance->frame.btn;

  if (instance->frame.saved_button == 0)
    instance->frame.saved_button = btn;

  btn = instance->frame.saved_button;

  // Reconstruction of the data

  if (s_v2_phoenix_counter_mode == 0) {
    if ((instance->frame.cnt + 1) > 0xFFFF) {
      instance->frame.cnt = 0;
    } else {
      instance->frame.cnt += 1;
    }
  } else if (s_v2_phoenix_counter_mode == 1) {
    // Mode 1 (ofex like)
    // 0000 / 0001 / FFFE / FFFF
    if ((instance->frame.cnt + 0x1) > 0xFFFF) {
      instance->frame.cnt = 0;
    } else if (instance->frame.cnt >= 0x1 && instance->frame.cnt != 0xFFFE) {
      instance->frame.cnt = 0xFFFE;
    } else {
      instance->frame.cnt++;
    }
  } else {
    // Mode 2 (0 to 4)
    // 0x0000 / 0x0001 / 0x0002 / 0x0003 / 0x0004
    if (instance->frame.cnt >= 0x0004) {
      instance->frame.cnt = 0;
    } else {
      instance->frame.cnt++;
    }
  }

  uint64_t local_data_rev =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit + 4);

  uint16_t encrypted_counter = (uint16_t)encrypt_counter(local_data_rev, instance->frame.cnt);

  instance->frame.data =
      subghz_bits_reverse_key((uint64_t)(((uint64_t)encrypted_counter << 40) |
                                         ((uint64_t)btn << 32) | (uint64_t)instance->frame.serial),
                              instance->frame.data_count_bit + 4);

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 60);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 6);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (!SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    }
  }
  return true;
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

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_v2_phoenix_counter_mode = (uint8_t)tmp_counter_mode;
    } else {
      s_v2_phoenix_counter_mode = 0;
    }

    check_remote_controller(&instance->frame);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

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

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case PHOENIX_V2_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 60) < TIMING.te_delta * 30)) {
        instance->rx.parser_step = PHOENIX_V2_FOUND_START_BIT;
      }
      break;
    case PHOENIX_V2_FOUND_START_BIT:
      if (level && (DURATION_DIFF(duration, (TIMING.te_short * 6)) < TIMING.te_delta * 4)) {
        // Found start bit
        instance->rx.parser_step = PHOENIX_V2_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = PHOENIX_V2_RESET;
      }
      break;
    case PHOENIX_V2_SAVE_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_short * 10 + TIMING.te_delta)) {
          instance->rx.parser_step = PHOENIX_V2_FOUND_START_BIT;
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          break;
        } else {
          instance->rx.te_last = duration;
          instance->rx.parser_step = PHOENIX_V2_CHECK_DURATION;
        }
      }
      break;
    case PHOENIX_V2_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 3)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = PHOENIX_V2_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 3) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = PHOENIX_V2_SAVE_DURATION;
        } else {
          instance->rx.parser_step = PHOENIX_V2_RESET;
        }
      } else {
        instance->rx.parser_step = PHOENIX_V2_RESET;
      }
      break;
  }
}

static uint16_t encrypt_counter(uint64_t full_key, uint16_t counter) {
  uint8_t xor_key1 = (uint8_t)(full_key >> 24);          // First byte of serial
  uint8_t xor_key2 = (uint8_t)((full_key >> 16) & 0xFF); // Second byte of serial

  uint8_t byte2 = (uint8_t)(counter >> 8);   // First counter byte
  uint8_t byte1 = (uint8_t)(counter & 0xFF); // Second counter byte

  // See decrypt function before reading these comments
  for (int i = 0; i < 16; i++) {
    // The key to reversing the process is that the MSB of the *current* byte2
    // tells us what the MSB of the *previous* byte1 was. This allows us to
    // determine if the conditional XOR was applied before?.
    uint8_t msb_of_prev_byte1 = byte2 & 0x80;

    if (msb_of_prev_byte1 == 0) {
      // reverse the XOR.
      byte2 ^= xor_key2;
      byte1 ^= xor_key1;
    }

    // Perform the bit shuffle in reverse
    // Store the least significant bit (LSB) of the current byte1.
    uint8_t lsb_of_current_byte1 = byte1 & 1;

    byte2 = (byte2 << 1) | lsb_of_current_byte1;
    byte1 = (byte1 >> 1) | msb_of_prev_byte1;
  }

  return (uint16_t)byte1 << 8 | byte2;
}

static uint16_t decrypt_counter(uint64_t full_key) {
  uint16_t encrypted_value = (uint16_t)((full_key >> 40) & 0xFFFF);

  uint8_t byte1 = (uint8_t)(encrypted_value >> 8);   // First encrypted counter byte
  uint8_t byte2 = (uint8_t)(encrypted_value & 0xFF); // Second encrypted counter byte

  uint8_t xor_key1 = (uint8_t)(full_key >> 24);          // First byte of serial
  uint8_t xor_key2 = (uint8_t)((full_key >> 16) & 0xFF); // Second byte of serial

  for (int i = 0; i < 16; i++) {
    // Store the most significant bit (MSB) of byte1.
    // The check `(msb_of_byte1 == 0)` will determine if we apply the XOR keys.
    uint8_t msb_of_byte1 = byte1 & 0x80;

    // Store the least significant bit (LSB) of byte2.
    uint8_t lsb_of_byte2 = byte2 & 1;

    // Perform a bit shuffle between the two bytes
    byte2 = (byte2 >> 1) | msb_of_byte1;
    byte1 = (byte1 << 1) | lsb_of_byte2;

    // Conditionally apply the XOR keys based on the original MSB of byte1.
    if (msb_of_byte1 == 0) {
      byte1 ^= xor_key1;
      // The mask `& 0x7F` clears the MSB of byte2 after the XOR.
      byte2 = (byte2 ^ xor_key2) & 0x7F;
    }
  }

  return (uint16_t)byte2 << 8 | byte1;
}

static void check_remote_controller(subghz_frame_t *instance) {
  // 2022.08 - @Skorpionm
  // 2025.07 - @xMasterX & @RocketGod-git
  // Fully supported now, with button switch and add manually

  // Key samples
  // Full key example: 0xC63E01B9615720 - after subghz_bits_reverse_key was applied
  // Serial - B9615720
  // Button - 01
  // Encrypted -> Decrypted counters
  // C63E - 025C
  // BCC1 - 025D
  // 3341 - 025E
  // 49BE - 025F
  // 99D3 - 0260
  // E32C - 0261

  uint64_t data_rev = subghz_bits_reverse_key(instance->data, instance->data_count_bit + 4);

  instance->serial = data_rev & 0xFFFFFFFF;
  instance->cnt = decrypt_counter(data_rev);
  instance->btn = (data_rev >> 32) & 0xF;
  // encrypted cnt is (data_rev >> 40) & 0xFFFF
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;

  ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);

  if (!subghz_fields_rewind(fields)) {
    return ESP_ERR_INVALID_ARG;
  }

  uint32_t tmp_counter_mode;
  if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
    s_v2_phoenix_counter_mode = (uint8_t)tmp_counter_mode;
  } else {
    s_v2_phoenix_counter_mode = 0;
  }
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;
  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "V2 Phoenix %dbit\r\n"
                         "Key:%05lX%08lX\r\n"
                         "Sn:0x%07lX \r\n"
                         "Cnt:%04lX\r\n"
                         "Btn:%X\r\n",
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data >> 32) & 0xFFFFFFFF,
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.serial,
                         instance->frame.cnt,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_phoenix_v2 = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
