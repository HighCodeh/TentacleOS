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
// Upstream 4670a4cbe84a, lib/subghz/protocols/dooya.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_DOOYA";

#define DOYA_SINGLE_CHANNEL 0xFF

#define DOOYA_BTN_UP_LONG    0x11
#define DOOYA_BTN_UP_SHORT   0x1E
#define DOOYA_BTN_DOWN_LONG  0x33
#define DOOYA_BTN_DOWN_SHORT 0x3C
#define DOOYA_BTN_STOP       0x55

static const subghz_timing_t TIMING = {
    .te_short = 366,
    .te_long = 733,
    .te_delta = 120,
    .frame_bits = 40,
};

typedef enum {
  DOOYA_RESET = 0,
  DOOYA_FOUND_START_BIT,
  DOOYA_SAVE_DURATION,
  DOOYA_CHECK_DURATION,
} subghz_dooya_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance);

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  instance->frame.btn =
      (instance->frame.saved_button ? instance->frame.saved_button : DOOYA_BTN_STOP);

  instance->frame.data = (instance->frame.data & 0xFFFFFFFF00ULL) | instance->frame.btn;

  size_t index = 0;
  // 1 header + 2 start bit + 2 per data bit
  size_t size_upload = (instance->frame.data_count_bit * 2) + 3;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  if (SUBGHZ_BIT(instance->frame.data, 0)) {
    instance->tx.upload[index++] =
        subghz_pulse_make(false, (uint32_t)TIMING.te_long * 12 + TIMING.te_long);
  } else {
    instance->tx.upload[index++] =
        subghz_pulse_make(false, (uint32_t)TIMING.te_long * 12 + TIMING.te_short);
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 13);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 2);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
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

    check_remote_controller(&instance->frame);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case DOOYA_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 12) < TIMING.te_delta * 20)) {
        instance->rx.parser_step = DOOYA_FOUND_START_BIT;
      }
      break;

    case DOOYA_FOUND_START_BIT:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_long * 2) < TIMING.te_delta * 3) {
          instance->rx.parser_step = DOOYA_SAVE_DURATION;
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
        } else {
          instance->rx.parser_step = DOOYA_RESET;
        }
      } else if (DURATION_DIFF(duration, TIMING.te_short * 13) < TIMING.te_delta * 5) {
        break;
      } else {
        instance->rx.parser_step = DOOYA_RESET;
      }
      break;

    case DOOYA_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = DOOYA_CHECK_DURATION;
      } else {
        instance->rx.parser_step = DOOYA_RESET;
      }
      break;

    case DOOYA_CHECK_DURATION:
      if (!level) {
        if (duration >= (TIMING.te_long * 4)) {
          // add last bit
          if (DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->rx, 0);
          } else if (DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 2) {
            subghz_bits_add_bit(&instance->rx, 1);
          } else {
            instance->rx.parser_step = DOOYA_RESET;
            break;
          }
          instance->rx.parser_step = DOOYA_FOUND_START_BIT;
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          break;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = DOOYA_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta * 2) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = DOOYA_SAVE_DURATION;
        } else {
          instance->rx.parser_step = DOOYA_RESET;
        }
      } else {
        instance->rx.parser_step = DOOYA_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  /*
   * 																serial       s/m  ch      key
   * long press down   X * E1DC030533, 40b 			111000011101110000000011 0000 0101 0011 0011
   *
   * short press down  3 * E1DC030533, 40b			111000011101110000000011 0000 0101 0011 0011
   *                   3 * E1DC03053C, 40b 	        111000011101110000000011 0000 0101 0011 1100
   *
   * press stop        X * E1DC030555, 40b			111000011101110000000011 0000 0101 0101 0101
   *
   * long press up     X * E1DC030511, 40b			111000011101110000000011 0000 0101 0001 0001
   *
   * short press up    3 * E1DC030511, 40b			111000011101110000000011 0000 0101 0001 0001
   *                   3 * E1DC03051E, 40b		    111000011101110000000011 0000 0101 0001 1110
   *
   * serial: 3 byte serial number
   * s/m: single (b0000) / multi (b0001) channel console
   * ch: channel if single (always b0101) or multi
   * key: 0b00010001 - long press up
   *      0b00011110 - short press up
   *      0b00110011 - long press down
   *      0b00111100 - short press down
   *      0b01010101 - press stop
   *      0b01111001 - press up + down
   *      0b10000000 - press up + stop
   *      0b10000001 - press down + stop
   *      0b11001100 - press P2
   *
   */

  instance->serial = (instance->data >> 16);
  if ((instance->data >> 12) & 0x0F) {
    instance->cnt = (instance->data >> 8) & 0x0F;
  } else {
    instance->cnt = DOYA_SINGLE_CHANNEL;
  }
  instance->btn = instance->data & 0xFF;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static const char *get_name_button(uint8_t btn) {
  const char *btn_name;
  switch (btn) {
    case 0b00010001:
      btn_name = "Up_Long";
      break;
    case 0b00011110:
      btn_name = "Up_Short";
      break;
    case 0b00110011:
      btn_name = "Down_Long";
      break;
    case 0b00111100:
      btn_name = "Down_Short";
      break;
    case 0b01010101:
      btn_name = "Stop";
      break;
    case 0b01111001:
      btn_name = "Up+Down";
      break;
    case 0b10000000:
      btn_name = "Up+Stop";
      break;
    case 0b10000001:
      btn_name = "Down+Stop";
      break;
    case 0b11001100:
      btn_name = "P2";
      break;
    default:
      btn_name = "Unknown";
      break;
  }
  return btn_name;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%010llX\r\n"
                         "Sn:0x%08lX\r\n"
                         "Btn:%X - %s\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         instance->frame.data,
                         instance->frame.serial,
                         instance->frame.btn,
                         get_name_button(instance->frame.btn));
  if (instance->frame.cnt == DOYA_SINGLE_CHANNEL) {
    subghz_text_cat_printf(output, "Ch:Single\r\n");
  } else {
    subghz_text_cat_printf(output, "Ch:%lu\r\n", instance->frame.cnt);
  }
}

const subghz_codec_ops_t g_subghz_dooya = {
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
