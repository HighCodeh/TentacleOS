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
// Upstream 4670a4cbe84a, lib/subghz/protocols/chamberlain_code.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_CHAMB_CODE";

#define CHAMBERLAIN_CODE_BIT_STOP 0b0001
#define CHAMBERLAIN_CODE_BIT_1    0b0011
#define CHAMBERLAIN_CODE_BIT_0    0b0111

#define CHAMBERLAIN_7_CODE_MASK 0xF000000FF0F
#define CHAMBERLAIN_8_CODE_MASK 0xF00000F00F
#define CHAMBERLAIN_9_CODE_MASK 0xF000000000F

#define CHAMBERLAIN_7_CODE_MASK_CHECK 0x10000001101
#define CHAMBERLAIN_8_CODE_MASK_CHECK 0x1000001001
#define CHAMBERLAIN_9_CODE_MASK_CHECK 0x10000000001

#define CHAMBERLAIN_7_CODE_DIP_PATTERN "%c%c%c%c%c%c%c"
#define CHAMBERLAIN_7_CODE_DATA_TO_DIP(dip)                                               \
  (dip & 0x0040 ? '1' : '0'), (dip & 0x0020 ? '1' : '0'), (dip & 0x0010 ? '1' : '0'),     \
      (dip & 0x0008 ? '1' : '0'), (dip & 0x0004 ? '1' : '0'), (dip & 0x0002 ? '1' : '0'), \
      (dip & 0x0001 ? '1' : '0')

#define CHAMBERLAIN_8_CODE_DIP_PATTERN "%c%c%c%c%cx%c%c"
#define CHAMBERLAIN_8_CODE_DATA_TO_DIP(dip)                                               \
  (dip & 0x0080 ? '1' : '0'), (dip & 0x0040 ? '1' : '0'), (dip & 0x0020 ? '1' : '0'),     \
      (dip & 0x0010 ? '1' : '0'), (dip & 0x0008 ? '1' : '0'), (dip & 0x0001 ? '1' : '0'), \
      (dip & 0x0002 ? '1' : '0')

#define CHAMBERLAIN_9_CODE_DIP_PATTERN "%c%c%c%c%c%c%c%c%c"
#define CHAMBERLAIN_9_CODE_DATA_TO_DIP(dip)                                               \
  (dip & 0x0100 ? '1' : '0'), (dip & 0x0080 ? '1' : '0'), (dip & 0x0040 ? '1' : '0'),     \
      (dip & 0x0020 ? '1' : '0'), (dip & 0x0010 ? '1' : '0'), (dip & 0x0008 ? '1' : '0'), \
      (dip & 0x0001 ? '1' : '0'), (dip & 0x0002 ? '1' : '0'), (dip & 0x0004 ? '1' : '0')

static const subghz_timing_t TIMING = {
    .te_short = 1000,
    .te_long = 3000,
    .te_delta = 200,
    .frame_bits = 10,
};

typedef enum {
  CHAMB_CODE_RESET = 0,
  CHAMB_CODE_FOUND_START_BIT,
  CHAMB_CODE_SAVE_DURATION,
  CHAMB_CODE_CHECK_DURATION,
} subghz_chamb_code_decoder_step_t;

static uint64_t chamb_bit_to_code(uint64_t data, uint8_t size) {
  uint64_t data_res = 0;
  for (uint8_t i = 0; i < size; i++) {
    if (!(SUBGHZ_BIT(data, size - i - 1))) {
      data_res = data_res << 4 | CHAMBERLAIN_CODE_BIT_0;
    } else {
      data_res = data_res << 4 | CHAMBERLAIN_CODE_BIT_1;
    }
  }
  return data_res;
}

static bool build_waveform(subghz_codec_state_t *instance) {
  uint64_t data = chamb_bit_to_code(instance->frame.data, instance->frame.data_count_bit);

  switch (instance->frame.data_count_bit) {
    case 7:
      data = ((data >> 4) << 16) | (data & 0xF) << 4 | CHAMBERLAIN_7_CODE_MASK_CHECK;
      break;
    case 8:
      data = ((data >> 12) << 16) | (data & 0xFF) << 4 | CHAMBERLAIN_8_CODE_MASK_CHECK;
      break;
    case 9:
      data = (data << 4) | CHAMBERLAIN_9_CODE_MASK_CHECK;
      break;

    default:

      return false;
      break;
  }
#define UPLOAD_HEX_DATA_SIZE 10
  uint8_t upload_hex_data[UPLOAD_HEX_DATA_SIZE] = {0};
  size_t upload_hex_count_bit = 0;

  // insert guard time
  for (uint8_t i = 0; i < 36; i++) {
    subghz_bits_set_bit_array(0, upload_hex_data, upload_hex_count_bit++, UPLOAD_HEX_DATA_SIZE);
  }

  // insert data
  switch (instance->frame.data_count_bit) {
    case 7:
    case 9:
      for (uint8_t i = 44; i > 0; i--) {
        if (!SUBGHZ_BIT(data, i - 1)) {
          subghz_bits_set_bit_array(
              0, upload_hex_data, upload_hex_count_bit++, UPLOAD_HEX_DATA_SIZE);
        } else {
          subghz_bits_set_bit_array(
              1, upload_hex_data, upload_hex_count_bit++, UPLOAD_HEX_DATA_SIZE);
        }
      }
      break;
    case 8:
      for (uint8_t i = 40; i > 0; i--) {
        if (!SUBGHZ_BIT(data, i - 1)) {
          subghz_bits_set_bit_array(
              0, upload_hex_data, upload_hex_count_bit++, UPLOAD_HEX_DATA_SIZE);
        } else {
          subghz_bits_set_bit_array(
              1, upload_hex_data, upload_hex_count_bit++, UPLOAD_HEX_DATA_SIZE);
        }
      }
      break;
  }

  instance->tx.size_upload =
      subghz_bits_pack(upload_hex_data, upload_hex_count_bit, &instance->tx, TIMING.te_short);

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if (instance->frame.data_count_bit > TIMING.frame_bits) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static bool to_bit(uint64_t *data, uint8_t size) {
  uint64_t data_tmp = data[0];
  uint64_t data_res = 0;
  for (uint8_t i = 0; i < size; i++) {
    if ((data_tmp & 0xFll) == CHAMBERLAIN_CODE_BIT_0) {
      SUBGHZ_WRITE_BIT(data_res, i, 0);
    } else if ((data_tmp & 0xFll) == CHAMBERLAIN_CODE_BIT_1) {
      SUBGHZ_WRITE_BIT(data_res, i, 1);
    } else {
      return false;
    }
    data_tmp >>= 4;
  }
  data[0] = data_res;
  return true;
}

static bool rx_check_mask_and_parse(subghz_codec_state_t *instance) {
  if (instance->rx.decode_count_bit > TIMING.frame_bits + 1)
    return false;

  if ((instance->rx.decode_data & CHAMBERLAIN_7_CODE_MASK) == CHAMBERLAIN_7_CODE_MASK_CHECK) {
    instance->rx.decode_count_bit = 7;
    instance->rx.decode_data &= ~CHAMBERLAIN_7_CODE_MASK;
    instance->rx.decode_data =
        (instance->rx.decode_data >> 12) | ((instance->rx.decode_data >> 4) & 0xF);
  } else if ((instance->rx.decode_data & CHAMBERLAIN_8_CODE_MASK) ==
             CHAMBERLAIN_8_CODE_MASK_CHECK) {
    instance->rx.decode_count_bit = 8;
    instance->rx.decode_data &= ~CHAMBERLAIN_8_CODE_MASK;
    instance->rx.decode_data = instance->rx.decode_data >> 4 | CHAMBERLAIN_CODE_BIT_0
                                                                   << 8; // DIP 6 no use
  } else if ((instance->rx.decode_data & CHAMBERLAIN_9_CODE_MASK) ==
             CHAMBERLAIN_9_CODE_MASK_CHECK) {
    instance->rx.decode_count_bit = 9;
    instance->rx.decode_data &= ~CHAMBERLAIN_9_CODE_MASK;
    instance->rx.decode_data >>= 4;
  } else {
    return false;
  }
  return to_bit(&instance->rx.decode_data, instance->rx.decode_count_bit);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;
  switch (instance->rx.parser_step) {
    case CHAMB_CODE_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 39) < TIMING.te_delta * 20)) {
        // Found header Chamb_Code
        instance->rx.parser_step = CHAMB_CODE_FOUND_START_BIT;
      }
      break;
    case CHAMB_CODE_FOUND_START_BIT:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        // Found start bit Chamb_Code
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.decode_data = instance->rx.decode_data << 4 | CHAMBERLAIN_CODE_BIT_STOP;
        instance->rx.decode_count_bit++;
        instance->rx.parser_step = CHAMB_CODE_SAVE_DURATION;
      } else {
        instance->rx.parser_step = CHAMB_CODE_RESET;
      }
      break;
    case CHAMB_CODE_SAVE_DURATION:
      if (!level) { // save interval
        if (duration > TIMING.te_short * 5) {
          if (instance->rx.decode_count_bit >= TIMING.frame_bits) {
            instance->frame.serial = 0x0;
            instance->frame.btn = 0x0;
            if (rx_check_mask_and_parse(instance)) {
              instance->frame.data = instance->rx.decode_data;
              instance->frame.data_count_bit = instance->rx.decode_count_bit;
              subghz_codec_emit(instance);
            }
          }
          instance->rx.parser_step = CHAMB_CODE_RESET;
        } else {
          instance->rx.te_last = duration;
          instance->rx.parser_step = CHAMB_CODE_CHECK_DURATION;
        }
      } else {
        instance->rx.parser_step = CHAMB_CODE_RESET;
      }
      break;
    case CHAMB_CODE_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF( // Found stop bit Chamb_Code
                 instance->rx.te_last,
                 TIMING.te_short * 3) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          instance->rx.decode_data = instance->rx.decode_data << 4 | CHAMBERLAIN_CODE_BIT_STOP;
          instance->rx.decode_count_bit++;
          instance->rx.parser_step = CHAMB_CODE_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short * 2) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 2) < TIMING.te_delta)) {
          instance->rx.decode_data = instance->rx.decode_data << 4 | CHAMBERLAIN_CODE_BIT_1;
          instance->rx.decode_count_bit++;
          instance->rx.parser_step = CHAMB_CODE_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta)) {
          instance->rx.decode_data = instance->rx.decode_data << 4 | CHAMBERLAIN_CODE_BIT_0;
          instance->rx.decode_count_bit++;
          instance->rx.parser_step = CHAMB_CODE_SAVE_DURATION;
        } else {
          instance->rx.parser_step = CHAMB_CODE_RESET;
        }
      } else {
        instance->rx.parser_step = CHAMB_CODE_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if (instance->frame.data_count_bit > TIMING.frame_bits) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  uint32_t code_found_lo = instance->frame.data & 0x00000000ffffffff;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);

  uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000ffffffff;

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%03lX\r\n"
                         "Yek:0x%03lX\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         code_found_lo,
                         code_found_reverse_lo);

  switch (instance->frame.data_count_bit) {
    case 7:
      subghz_text_cat_printf(output,
                             "DIP:" CHAMBERLAIN_7_CODE_DIP_PATTERN "\r\n",
                             CHAMBERLAIN_7_CODE_DATA_TO_DIP(code_found_lo));
      break;
    case 8:
      subghz_text_cat_printf(output,
                             "DIP:" CHAMBERLAIN_8_CODE_DIP_PATTERN "\r\n",
                             CHAMBERLAIN_8_CODE_DATA_TO_DIP(code_found_lo));
      break;
    case 9:
      subghz_text_cat_printf(output,
                             "DIP:" CHAMBERLAIN_9_CODE_DIP_PATTERN "\r\n",
                             CHAMBERLAIN_9_CODE_DATA_TO_DIP(code_found_lo));
      break;

    default:
      break;
  }
}

const subghz_codec_ops_t g_subghz_chamb_code = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 24,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
