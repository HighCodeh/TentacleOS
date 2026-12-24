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
// Upstream 4670a4cbe84a, lib/subghz/protocols/secplus_v1.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_SECPLUS_V1";

/*
 * Help
 * https://github.com/argilo/secplus
 * https://github.com/merbanan/rtl_433/blob/master/src/devices/secplus_v1.c
 */

#define SECPLUS_V1_BIT_ERR -1 // 0b0000
#define SECPLUS_V1_BIT_0   0  // 0b0001
#define SECPLUS_V1_BIT_1   1  // 0b0011
#define SECPLUS_V1_BIT_2   2  // 0b0111

#define SECPLUS_V1_PACKET_1_HEADER     0x00
#define SECPLUS_V1_PACKET_2_HEADER     0x02
#define SECPLUS_V1_PACKET_1_INDEX_BASE 0
#define SECPLUS_V1_PACKET_2_INDEX_BASE 21
#define SECPLUS_V1_PACKET_1_ACCEPTED   (1 << 0)
#define SECPLUS_V1_PACKET_2_ACCEPTED   (1 << 1)

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1500,
    .te_delta = 100,
    .frame_bits = 21,
};

typedef struct {
  subghz_codec_state_t state;
  uint8_t packet_accepted;
  uint8_t base_packet_index;
  uint8_t data_array[44];
} subghz_secplus_v1_rx_t;

typedef struct {
  subghz_codec_state_t state;
  uint8_t data_array[44];
} subghz_secplus_v1_tx_t;

typedef enum {
  SEC_PLUS_V1_RESET = 0,
  SEC_PLUS_V1_SEARCH_START_BIT,
  SEC_PLUS_V1_SAVE_DURATION,
  SEC_PLUS_V1_DECODER_DATA,
} subghz_sec_plus_v1_decoder_step_t;

static bool build_waveform(subghz_secplus_v1_tx_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->state.frame.data_count_bit * 2);
  if (size_upload > instance->state.tx.size_upload)
    return false;
  instance->state.tx.size_upload = size_upload;

  instance->state.tx.upload[index++] =
      subghz_pulse_make(false, (uint32_t)TIMING.te_short * (116 + 3));
  instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

  // Send data packet 1
  for (uint8_t i = SECPLUS_V1_PACKET_1_INDEX_BASE + 1; i < SECPLUS_V1_PACKET_1_INDEX_BASE + 21;
       i++) {
    switch (instance->data_array[i]) {
      case SECPLUS_V1_BIT_0:
        instance->state.tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
        break;
      case SECPLUS_V1_BIT_1:
        instance->state.tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)TIMING.te_short * 2);
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 2);
        break;
      case SECPLUS_V1_BIT_2:
        instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);
        break;

      default:

        return false;
        break;
    }
  }

  instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * (116));
  instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);

  // Send data packet 2
  for (uint8_t i = SECPLUS_V1_PACKET_2_INDEX_BASE + 1; i < SECPLUS_V1_PACKET_2_INDEX_BASE + 21;
       i++) {
    switch (instance->data_array[i]) {
      case SECPLUS_V1_BIT_0:
        instance->state.tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
        break;
      case SECPLUS_V1_BIT_1:
        instance->state.tx.upload[index++] =
            subghz_pulse_make(false, (uint32_t)TIMING.te_short * 2);
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 2);
        break;
      case SECPLUS_V1_BIT_2:
        instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);
        break;

      default:

        return false;
        break;
    }
  }

  return true;
}

static bool encode(subghz_secplus_v1_tx_t *instance) {
  uint32_t fixed = (instance->state.frame.data >> 32) & 0xFFFFFFFF;
  uint32_t rolling = instance->state.frame.data & 0xFFFFFFFF;

  uint8_t rolling_array[20] = {0};
  uint8_t fixed_array[20] = {0};
  uint32_t acc = 0;

  // increment the counter
  // rolling += 2; - old way
  //  Experemental case - we dont know counter size exactly, so just will be think that it is in
  //  range of 0xE6000000 - 0xFFFFFFFF

  if ((rolling + 1) > 0xFFFFFFFF) {
    rolling = 0xE6000000;
  } else {
    rolling += 1;
  }
  if (rolling < 0xE6000000)
    rolling = 0xE6000000;

  // update data
  instance->state.frame.data &= 0xFFFFFFFF00000000;
  instance->state.frame.data |= rolling;

  if (fixed > 0xCFD41B90) {
    return false;
  }

  rolling = subghz_bits_reverse_key(rolling, 32);

  for (int i = 19; i > -1; i--) {
    rolling_array[i] = rolling % 3;
    rolling /= 3;
    fixed_array[i] = fixed % 3;
    fixed /= 3;
  }

  instance->data_array[SECPLUS_V1_PACKET_1_INDEX_BASE] = SECPLUS_V1_PACKET_1_HEADER;
  instance->data_array[SECPLUS_V1_PACKET_2_INDEX_BASE] = SECPLUS_V1_PACKET_2_HEADER;

  // encode packet 1
  for (uint8_t i = 1; i < 11; i++) {
    acc += rolling_array[i - 1];
    instance->data_array[i * 2 - 1] = rolling_array[i - 1];
    acc += fixed_array[i - 1];
    instance->data_array[i * 2] = acc % 3;
  }

  acc = 0;
  // encode packet 2
  for (uint8_t i = 11; i < 21; i++) {
    acc += rolling_array[i - 1];
    instance->data_array[i * 2] = rolling_array[i - 1];
    acc += fixed_array[i - 1];
    instance->data_array[i * 2 + 1] = acc % 3;
  }

  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_secplus_v1_tx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, 2 * TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    if (!encode(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      ;
      break;
    }

    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->state.tx.is_running = true;
  } while (false);

  return ret;
}

static void decode(subghz_secplus_v1_rx_t *instance) {
  uint32_t rolling = 0;
  uint32_t fixed = 0;
  uint32_t acc = 0;
  uint8_t digit = 0;

  // decode packet 1
  for (uint8_t i = 1; i < 21; i += 2) {
    digit = instance->data_array[i];
    rolling = (rolling * 3) + digit;
    acc += digit;

    digit = (60 + instance->data_array[i + 1] - acc) % 3;
    fixed = (fixed * 3) + digit;
    acc += digit;
  }

  acc = 0;
  // decode packet 2
  for (uint8_t i = 22; i < 42; i += 2) {
    digit = instance->data_array[i];
    rolling = (rolling * 3) + digit;
    acc += digit;

    digit = (60 + instance->data_array[i + 1] - acc) % 3;
    fixed = (fixed * 3) + digit;
    acc += digit;
  }

  rolling = subghz_bits_reverse_key(rolling, 32);
  instance->state.frame.data = (uint64_t)fixed << 32 | rolling;

  instance->state.frame.data_count_bit = TIMING.frame_bits * 2;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_secplus_v1_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case SEC_PLUS_V1_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 120) < TIMING.te_delta * 120)) {
        // Found header Security+ 1.0
        instance->state.rx.parser_step = SEC_PLUS_V1_SEARCH_START_BIT;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->packet_accepted = 0;
        memset(instance->data_array, 0, sizeof(instance->data_array));
      }
      break;
    case SEC_PLUS_V1_SEARCH_START_BIT:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          instance->base_packet_index = SECPLUS_V1_PACKET_1_INDEX_BASE;
          instance->data_array[instance->state.rx.decode_count_bit + instance->base_packet_index] =
              SECPLUS_V1_BIT_0;
          instance->state.rx.decode_count_bit++;
          instance->state.rx.parser_step = SEC_PLUS_V1_SAVE_DURATION;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          instance->base_packet_index = SECPLUS_V1_PACKET_2_INDEX_BASE;
          instance->data_array[instance->state.rx.decode_count_bit + instance->base_packet_index] =
              SECPLUS_V1_BIT_2;
          instance->state.rx.decode_count_bit++;
          instance->state.rx.parser_step = SEC_PLUS_V1_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = SEC_PLUS_V1_RESET;
        }
      } else {
        instance->state.rx.parser_step = SEC_PLUS_V1_RESET;
      }
      break;
    case SEC_PLUS_V1_SAVE_DURATION:
      if (!level) { // save interval
        if (DURATION_DIFF(duration, TIMING.te_short * 120) < TIMING.te_delta * 120) {
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            if (instance->base_packet_index == SECPLUS_V1_PACKET_1_INDEX_BASE)
              instance->packet_accepted |= SECPLUS_V1_PACKET_1_ACCEPTED;
            if (instance->base_packet_index == SECPLUS_V1_PACKET_2_INDEX_BASE)
              instance->packet_accepted |= SECPLUS_V1_PACKET_2_ACCEPTED;

            if (instance->packet_accepted ==
                (SECPLUS_V1_PACKET_1_ACCEPTED | SECPLUS_V1_PACKET_2_ACCEPTED)) {
              decode(instance);

              subghz_codec_emit(&instance->state);
              instance->state.rx.parser_step = SEC_PLUS_V1_RESET;
            }
          }
          instance->state.rx.parser_step = SEC_PLUS_V1_SEARCH_START_BIT;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
        } else {
          instance->state.rx.te_last = duration;
          instance->state.rx.parser_step = SEC_PLUS_V1_DECODER_DATA;
        }
      } else {
        instance->state.rx.parser_step = SEC_PLUS_V1_RESET;
      }
      break;
    case SEC_PLUS_V1_DECODER_DATA:
      if (level && (instance->state.rx.decode_count_bit <= TIMING.frame_bits)) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 3) <
             TIMING.te_delta * 3) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          instance->data_array[instance->state.rx.decode_count_bit + instance->base_packet_index] =
              SECPLUS_V1_BIT_0;
          instance->state.rx.decode_count_bit++;
          instance->state.rx.parser_step = SEC_PLUS_V1_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 2) <
                    TIMING.te_delta * 2) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 2) < TIMING.te_delta * 2)) {
          instance->data_array[instance->state.rx.decode_count_bit + instance->base_packet_index] =
              SECPLUS_V1_BIT_1;
          instance->state.rx.decode_count_bit++;
          instance->state.rx.parser_step = SEC_PLUS_V1_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta * 3)) {
          instance->data_array[instance->state.rx.decode_count_bit + instance->base_packet_index] =
              SECPLUS_V1_BIT_2;
          instance->state.rx.decode_count_bit++;
          instance->state.rx.parser_step = SEC_PLUS_V1_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = SEC_PLUS_V1_RESET;
        }
      } else {
        instance->state.rx.parser_step = SEC_PLUS_V1_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_secplus_v1_rx_t *instance = context;
  return subghz_frame_read_bits(&instance->state.frame, fields, 2 * TIMING.frame_bits);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_secplus_v1_rx_t *instance = context;

  uint32_t fixed = (instance->state.frame.data >> 32) & 0xFFFFFFFF;
  instance->state.frame.cnt = instance->state.frame.data & 0xFFFFFFFF;

  instance->state.frame.btn = fixed % 3;
  uint8_t id0 = (fixed / 3) % 3;
  uint8_t id1 = (fixed / 9) % 3;
  uint16_t pin = 0;

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:%lX%08lX\r\n"
                         "id1:%d id0:%d",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)instance->state.frame.data,
                         id1,
                         id0);

  if (id1 == 0) {
    // (fixed // 3**3) % (3**7)    3^3=27  3^73=72187

    instance->state.frame.serial = (fixed / 27) % 2187;
    // pin = (fixed // 3**10) % (3**9)  3^10=59049 3^9=19683
    pin = (fixed / 59049) % 19683;

    if (pin <= 9999) {
      subghz_text_cat_printf(output, " pin:%d", pin);
    } else if (pin <= 11029) {
      subghz_text_cat_printf(output, " pin:enter");
    }

    int pin_suffix = 0;
    // pin_suffix = (fixed // 3**19) % 3   3^19=1162261467
    pin_suffix = (fixed / 1162261467) % 3;

    if (pin_suffix == 1) {
      subghz_text_cat_printf(output, " #\r\n");
    } else if (pin_suffix == 2) {
      subghz_text_cat_printf(output, " *\r\n");
    } else {
      subghz_text_cat_printf(output, "\r\n");
    }

    subghz_text_cat_printf(output,
                           "Sn:0x%08lX\r\n"
                           "Cnt:%08lX "
                           "SwID:0x%X\r\n",
                           instance->state.frame.serial,
                           instance->state.frame.cnt,
                           instance->state.frame.btn);
  } else {
    // id = fixed / 27;
    instance->state.frame.serial = fixed / 27;
    if (instance->state.frame.btn == 1) {
      subghz_text_cat_printf(output, " Btn:left\r\n");
    } else if (instance->state.frame.btn == 0) {
      subghz_text_cat_printf(output, " Btn:middle\r\n");
    } else if (instance->state.frame.btn == 2) { //-V547
      subghz_text_cat_printf(output, " Btn:right\r\n");
    }

    subghz_text_cat_printf(output,
                           "Sn:0x%08lX\r\n"
                           "Cnt:%08lX "
                           "SwID:0x%X\r\n",
                           instance->state.frame.serial,
                           instance->state.frame.cnt,
                           instance->state.frame.btn);
  }
}

const subghz_codec_ops_t g_subghz_secplus_v1 = {
    .decoder_size = sizeof(subghz_secplus_v1_rx_t),
    .encoder_size = sizeof(subghz_secplus_v1_tx_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
