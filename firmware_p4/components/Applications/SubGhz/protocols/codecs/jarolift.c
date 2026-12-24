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
// Upstream 4670a4cbe84a, lib/subghz/protocols/jarolift.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"
#include "subghz_keeloq_frame.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_JAROLIFT";

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 167,
    .frame_bits = 72,
};

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;
  subghz_keys_t *keystore;
} subghz_jarolift_rx_t;

typedef struct {
  subghz_codec_state_t state;
  subghz_keys_t *keystore;
} subghz_jarolift_tx_t;

typedef enum {
  JAROLIFT_RESET = 0,
  JAROLIFT_CHECK_PREAMBULA,
  JAROLIFT_SAVE_DURATION,
  JAROLIFT_CHECK_DURATION,
} subghz_jarolift_decoder_step_t;

// Encoder

// Pre define function

static void remote_controller(subghz_frame_t *instance, subghz_keys_t *keystore);

static bool gen_data(subghz_jarolift_tx_t *instance, uint8_t btn) {
  if (instance->state.frame.saved_button == 0)
    instance->state.frame.saved_button = btn;

  btn = instance->state.frame.saved_button;

  if ((instance->state.frame.cnt + 1) > 0xFFFF) {
    instance->state.frame.cnt = 0;
  } else {
    instance->state.frame.cnt += 1;
  }

  //(instance->state.frame.seed >> 8) = 8 bit grouping channel 0-7
  uint32_t hop_decrypted = (uint64_t)((instance->state.frame.seed >> 8) & 0xFF) << 24 |
                           ((instance->state.frame.serial & 0xFF) << 16) |
                           (instance->state.frame.cnt & 0xFFFF);

  uint64_t hop_encrypted = 0;
  for (subghz_key_t *manufacture_code = instance->keystore->items;
       manufacture_code < instance->keystore->items + instance->keystore->count;
       ++manufacture_code) {
    if (manufacture_code->type == KEELOQ_LEARNING_NORMAL_JAROLIFT) {
      // Normal Learning
      uint64_t man =
          subghz_keeloq_frame_normal_learning(instance->state.frame.serial, manufacture_code->key);
      hop_encrypted = subghz_keeloq_frame_encrypt(hop_decrypted, man);
      break;
    }
  }

  // If we got some issue, return false
  if (hop_encrypted == 0) {
    return false;
  }
  uint64_t fix = (uint64_t)btn << 60 |
                 ((uint64_t)(instance->state.frame.serial & 0xFFFFFFF) << 32) | hop_encrypted;

  instance->state.frame.data = subghz_bits_reverse_key(fix, 64);
  //(instance->state.frame.seed & 0xFF) = 8 bit for grouping 8-16
  instance->state.frame.data_2 = subghz_bits_reverse_key((instance->state.frame.seed & 0xFF), 8);

  return true;
}

static bool build_waveform(subghz_jarolift_tx_t *instance, uint8_t btn) {
  // Gen new key
  if (!gen_data(instance, btn)) {
    return false;
  }

  size_t index = 0;

  // Start 14k us delay
  instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 18);

  // First header bit
  instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)1500);
  instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);

  // Finish header
  for (uint8_t i = 8; i > 0; i--) {
    instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
  }

  // After header
  instance->state.tx.upload[index - 1].duration = (uint32_t)3800; // Adjust last low duration

  for (uint8_t i = 64; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data, i - 1)) {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }

  // Send grouping byte
  for (uint8_t i = 8; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data_2, i - 1)) {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }

  // Set upload size after generating upload, fix it later
  instance->state.tx.size_upload = index;

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_jarolift_tx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      break;
    }

    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | key_data[i];
    }

    remote_controller(&instance->state.frame, instance->keystore);

    build_waveform(instance, instance->state.frame.btn);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data_2 >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->state.tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_jarolift_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case JAROLIFT_RESET:
      if ((level) && DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        instance->state.rx.parser_step = JAROLIFT_CHECK_PREAMBULA;
        instance->header_count++;
      }
      break;
    case JAROLIFT_CHECK_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->state.rx.parser_step = JAROLIFT_RESET;
        break;
      }
      if ((!level) && (instance->header_count == 8) &&
          (DURATION_DIFF(duration, TIMING.te_long * 5) < TIMING.te_delta * 6)) {
        // Found gap after header - 4000us +- 996us
        instance->state.rx.parser_step = JAROLIFT_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->header_count = 0;
        break;
      } else {
        instance->state.rx.parser_step = JAROLIFT_RESET;
        instance->header_count = 0;
      }
      break;
    case JAROLIFT_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = JAROLIFT_CHECK_DURATION;
      } else {
        instance->header_count = 0;
        instance->state.rx.parser_step = JAROLIFT_RESET;
      }
      break;
    case JAROLIFT_CHECK_DURATION:
      if (!level) {
        if (instance->state.rx.decode_count_bit == 64) {
          instance->state.frame.data = instance->state.rx.decode_data;
          instance->state.rx.decode_data = 0;
        }
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = JAROLIFT_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = JAROLIFT_SAVE_DURATION;
        } else {
          if (duration >= ((uint32_t)TIMING.te_long * 3)) {
            // Add endbit
            if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
              subghz_bits_add_bit(&instance->state.rx, 0);
            } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) <
                        TIMING.te_delta)) {
              subghz_bits_add_bit(&instance->state.rx, 1);
            }
            if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
              instance->state.frame.data_2 = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

              subghz_codec_emit(&instance->state);
            }

            instance->state.rx.parser_step = JAROLIFT_RESET;
            instance->state.rx.decode_data = 0;
            instance->state.rx.decode_count_bit = 0;
            instance->header_count = 0;
            break;
          }
          instance->state.rx.parser_step = JAROLIFT_RESET;
          instance->header_count = 0;
        }
      } else {
        instance->state.rx.parser_step = JAROLIFT_RESET;
        instance->header_count = 0;
      }
      break;
  }
}

static const char *get_button_name(uint8_t btn) {
  const char *btn_name;
  switch (btn) {
    case 0x1:
      btn_name = "Learn";
      break;
    case 0x2:
      btn_name = "Down";
      break;
    case 0x4:
      btn_name = "Stop";
      break;
    case 0x8:
      btn_name = "Up";
      break;
    default:
      btn_name = "Unkn";
      break;
  }
  return btn_name;
}

static void remote_controller(subghz_frame_t *instance, subghz_keys_t *keystore) {
  // Jarolift Decoder
  // 01.2026 - @xMasterX (MMX) & d82k & Steffen (@bastelbudenbuben de)

  // Key samples (reversed)
  // 0x821EB600EAC2EAD4 - Btn Up - cnt 0059 group 0100
  // 0x821EB6007D9BD66A - Btn Up - cnt 005A group 0100
  // 0x821EB600A029FA0E - Btn Up - cnt 005B group 0100

  uint32_t group = subghz_bits_reverse_key(instance->data_2, 8);
  uint64_t key = subghz_bits_reverse_key(instance->data, 64);
  bool ret = false;
  uint32_t decrypt = 0;
  instance->serial = (key >> 32) & 0xFFFFFFF;
  uint32_t hop = key & 0xFFFFFFFF;

  for (subghz_key_t *manufacture_code = keystore->items;
       manufacture_code < keystore->items + keystore->count;
       ++manufacture_code) {
    if (manufacture_code->type == KEELOQ_LEARNING_NORMAL_JAROLIFT) {
      uint64_t man = subghz_keeloq_frame_normal_learning(instance->serial, manufacture_code->key);
      decrypt = subghz_keeloq_frame_decrypt(hop, man);
      if (((decrypt >> 16) & 0xFF) == (instance->serial & 0xFF)) {
        ret = true;
      }
      break;
    }
  }
  if (ret) {
    instance->btn = (key >> 60) & 0xF;
    instance->seed = ((decrypt >> 24) << 8) | (group >> 8);
    instance->cnt = decrypt & 0xFFFF;

    if (instance->saved_button == 0)
      instance->saved_button = instance->btn;
  } else {
    instance->btn = 0;
    instance->serial = 0;
    instance->cnt = 0;
    instance->seed = 0;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_jarolift_rx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | key_data[i];
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_jarolift_rx_t *instance = context;
  remote_controller(&instance->state.frame, instance->keystore);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%0llX\r\n"
                         "Sn:%07lX  Btn:%01X - %s\r\n"
                         "Cnt:%04lX Group:%04lX\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         instance->state.frame.data,
                         instance->state.frame.serial,
                         instance->state.frame.btn,
                         get_button_name(instance->state.frame.btn),
                         instance->state.frame.cnt,
                         instance->state.frame.seed);
}

static void init_rx(void *context, subghz_keys_t *keys) {
  subghz_jarolift_rx_t *instance = context;
  instance->keystore = keys;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  subghz_jarolift_tx_t *instance = context;
  instance->keystore = keys;
}

const subghz_codec_ops_t g_subghz_jarolift = {
    .decoder_size = sizeof(subghz_jarolift_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_jarolift_tx_t),
    .capacity = 256,
    .repeat = 3,
    .init_tx = init_tx,
    .feed = feed,
    .save = subghz_frame_save_pair,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
