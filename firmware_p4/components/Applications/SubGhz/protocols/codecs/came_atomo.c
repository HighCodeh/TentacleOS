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
// Upstream 4670a4cbe84a, lib/subghz/protocols/came_atomo.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_CAME_ATOMO";

static const subghz_timing_t TIMING = {
    .te_short = 600,
    .te_long = 1200,
    .te_delta = 250,
    .frame_bits = 62,
};

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
} subghz_came_atomo_rx_t;

typedef enum {
  CAME_ATOMO_RESET = 0,
  CAME_ATOMO_DECODER_DATA,
} subghz_came_atomo_decoder_step_t;

static uint8_t s_came_atomo_counter_mode = 0;

/* The mini counter rotates for as long as the button is held, so every parcel of one
 * press is a different frame. Decode first and hash the serial instead. */

static void atomo_decrypt(uint8_t *buff);

static void atomo_encrypt(uint8_t *buff);

static uint64_t remote_controller(subghz_frame_t *instance);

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

      break;
  }
  return subghz_pulse_make(data.level, data.duration);
}

static void build_waveform(subghz_codec_state_t *instance, uint8_t btn) {
  size_t index = 0;

  subghz_manchester_encoder_state_t enc_state;
  subghz_manchester_encoder_reset(&enc_state);
  subghz_manchester_encoder_result_t result;

  uint8_t pack[8] = {};

  if (s_came_atomo_counter_mode == 0) {
    if ((instance->frame.cnt + 1) > 0xFFFF) {
      instance->frame.cnt = 0;
    } else {
      instance->frame.cnt += 1;
    }
  } else if (s_came_atomo_counter_mode == 1) {
    // Mode 1
    // 0000 / 0001 / FFFE / FFFF
    if ((instance->frame.cnt + 0x1) > 0xFFFF) {
      instance->frame.cnt = 0;
    } else if (instance->frame.cnt >= 0x1 && instance->frame.cnt != 0xFFFE) {
      instance->frame.cnt = 0xFFFE;
    } else {
      instance->frame.cnt++;
    }
  } else if (s_came_atomo_counter_mode == 2) {
    // Mode 2
    // 0x807B / 0x807C / 0x007B / 0x007C
    if (instance->frame.cnt != 0x807B && instance->frame.cnt != 0x807C &&
        instance->frame.cnt != 0x007B) {
      instance->frame.cnt = 0x807B;
    } else if (instance->frame.cnt == 0x807C) {
      instance->frame.cnt = 0x007B;
    } else {
      instance->frame.cnt++;
    }
  } else {
    // Mode 3 - Freeze counter
  }

  if (instance->frame.saved_button == 0)
    instance->frame.saved_button = btn;

  btn = instance->frame.saved_button;

  if (btn == 0x1) {
    btn = 0x0;
  } else if (btn == 0x2) {
    btn = 0x2;
  } else if (btn == 0x3) {
    btn = 0x4;
  } else if (btn == 0x4) {
    btn = 0x6;
  } else if (btn == 0x5) {
    btn = 0x0C;
  } else if (btn == 0x6) {
    btn = 0x0E;
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long * 15);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 60);

  // Btn counter 0x0 - 0x7F
  pack[0] = 0;
  for (uint8_t i = 0; i < 8; i++) {
    // pack[0] = (instance->frame.data_2 >> 56);
    pack[1] = (instance->frame.cnt >> 8);
    pack[2] = (instance->frame.cnt & 0xFF);
    pack[3] = ((instance->frame.data_2 >> 32) & 0xFF);
    pack[4] = ((instance->frame.data_2 >> 24) & 0xFF);
    pack[5] = ((instance->frame.data_2 >> 16) & 0xFF);
    pack[6] = ((instance->frame.data_2 >> 8) & 0xFF);
    pack[7] = (btn << 4);

    /* if (pack[0] == 0x7F) {
      pack[0] = 0;
    } else {
      pack[0] += (i + 1);
    }
    */
    switch (i) {
      case 0:
        pack[0] = 10; // 0A
        break;
      case 1:
        pack[0] = 30;
        break;
      case 2:
        pack[0] = 125; // 7D
        break;
      case 3:
        pack[0] = 126; // 7E
        break;
      case 4:
        pack[0] = 127; // 7F
        break;
      case 5:
        pack[0] = 0; // 00
        break;
      case 6:
        pack[0] = 1; // 01
        break;
      case 7:
        pack[0] = 3;
        break;

      default:
        break;
    }
    // 10 50 125 126 127 0 1 2

    atomo_encrypt(pack);
    uint32_t hi = (uint32_t)pack[0] << 24 | pack[1] << 16 | pack[2] << 8 | pack[3];
    uint32_t lo = (uint32_t)pack[4] << 24 | pack[5] << 16 | pack[6] << 8 | pack[7];
    instance->frame.data = (uint64_t)hi << 32 | lo;

    instance->frame.data ^= 0xFFFFFFFFFFFFFFFF;
    instance->frame.data >>= 4;
    instance->frame.data &= 0xFFFFFFFFFFFFFFF;

    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);

    for (uint8_t i = (instance->frame.data_count_bit - 2); i > 0; i--) {
      if (!subghz_manchester_encoder_advance(
              &enc_state, !SUBGHZ_BIT(instance->frame.data, i - 1), &result)) {
        instance->tx.upload[index++] = tx_add_duration_to_upload(result);
        subghz_manchester_encoder_advance(
            &enc_state, !SUBGHZ_BIT(instance->frame.data, i - 1), &result);
      }
      instance->tx.upload[index++] = tx_add_duration_to_upload(result);
    }
    instance->tx.upload[index] =
        tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));
    if (subghz_pulse_high(instance->tx.upload[index])) {
      index++;
    }
    // Send pause
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_delta * 272);
  }
  instance->tx.size_upload = index;
  instance->frame.cnt_2++;
  pack[0] = (instance->frame.cnt_2);
  pack[1] = (instance->frame.cnt >> 8);
  pack[2] = (instance->frame.cnt & 0xFF);
  pack[3] = ((instance->frame.data_2 >> 32) & 0xFF);
  pack[4] = ((instance->frame.data_2 >> 24) & 0xFF);
  pack[5] = ((instance->frame.data_2 >> 16) & 0xFF);
  pack[6] = ((instance->frame.data_2 >> 8) & 0xFF);
  pack[7] = (btn << 4);

  atomo_encrypt(pack);
  uint32_t hi = (uint32_t)pack[0] << 24 | pack[1] << 16 | pack[2] << 8 | pack[3];
  uint32_t lo = (uint32_t)pack[4] << 24 | pack[5] << 16 | pack[6] << 8 | pack[7];
  instance->frame.data = (uint64_t)hi << 32 | lo;

  instance->frame.data ^= 0xFFFFFFFFFFFFFFFF;
  instance->frame.data >>= 4;
  instance->frame.data &= 0xFFFFFFFFFFFFFFF;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    // The upload is sized for exactly this bit count, and the inner loop counter is a
    // uint8_t - a key file carrying any other Bit value runs the loop a different number
    // of times and walks off the buffer
    if (ESP_OK != subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_came_atomo_counter_mode = (uint8_t)tmp_counter_mode;
    } else {
      s_came_atomo_counter_mode = 0;
    }

    remote_controller(&instance->frame);
    build_waveform(instance, instance->frame.btn);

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

    res = ESP_OK;
  } while (false);

  return res;
}

static void reset(void *context) {
  subghz_came_atomo_rx_t *instance = context;
  instance->state.rx.parser_step = CAME_ATOMO_RESET;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_came_atomo_rx_t *instance = context;

  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;
  switch (instance->state.rx.parser_step) {
    case CAME_ATOMO_RESET:
      // There are two known options for the header: 72K us (TOP42R, TOP44R) or 12k us (found on
      // TOP44RBN) / 19k us (TOPD4REN)
      if ((!level) && ((DURATION_DIFF(duration, TIMING.te_long * 10) < TIMING.te_delta * 20) ||
                       (DURATION_DIFF(duration, TIMING.te_long * 16) < TIMING.te_delta * 10) ||
                       (DURATION_DIFF(duration, TIMING.te_long * 60) < TIMING.te_delta * 40))) {
        // Found header CAME
        instance->state.rx.parser_step = CAME_ATOMO_DECODER_DATA;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 1;
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_RESET,
                                  &instance->manchester_saved_state,
                                  NULL);
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_SHORT_LOW,
                                  &instance->manchester_saved_state,
                                  NULL);
      }
      break;
    case CAME_ATOMO_DECODER_DATA:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
        } else if (duration >= ((uint32_t)TIMING.te_long * 2 + TIMING.te_delta)) {
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 1;
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_RESET,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_SHORT_LOW,
                                    &instance->manchester_saved_state,
                                    NULL);
        } else {
          instance->state.rx.parser_step = CAME_ATOMO_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = CAME_ATOMO_RESET;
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

/* Returns the inverted and shifted frame the fields were read out of, which is what the
 * key is shown as. generic.data itself is left alone so this can run more than once. */
static uint64_t remote_controller(subghz_frame_t *instance) {
  /*
   * ***SkorP ver.***
   * 0x1fafef3ed0f7d9ef
   * 0x185fcc1531ee86e7
   * 0x184fa96912c567ff
   * 0x187f8a42f3dc38f7
   * 0x186f63915492a5cd
   * 0x181f40bab58bfac5
   * 0x180f25c696a01bdd
   * 0x183f06ed77b944d5
   * 0x182ef661d83d21a9
   * 0x18ded54a39247ea1
   * 0x18ceb0361a0f9fb9
   * 0x18fe931dfb16c0b1
   * 0x18ee7ace5c585d8b
   * ........
   * transmission consists of 99 parcels with increasing counter while holding down the button
   * with each new press, the counter in the encrypted part increases
   *
   * 0x1FAFF13ED0F7D9EF
   * 0x1FAFF11ED0F7D9EF
   * 0x1FAFF10ED0F7D9EF
   * 0x1FAFF0FED0F7D9EF
   * 0x1FAFF0EED0F7D9EF
   * 0x1FAFF0DED0F7D9EF
   * 0x1FAFF0CED0F7D9EF
   * 0x1FAFF0BED0F7D9EF
   * 0x1FAFF0AED0F7D9EF
   *
   *                   where     0x1FAF - parcel counter, 0хF0A - button press counter,
   *                           0xED0F7D9E - serial number, 0хF -  key
   * 0x1FAF parcel counter - 1 in the parcel queue ^ 0x185F =  0x07F0
   * 0x185f ^ 0x185F = 0x0000
   * 0x184f ^ 0x185F = 0x0010
   * 0x187f ^ 0x185F = 0x0020
   * .....
   * 0x182e ^ 0x185F = 0x0071
   * 0x18de ^ 0x185F = 0x0081
   * .....
   * 0x1e43 ^ 0x185F = 0x061C
   *                           where the last nibble is incremented every 8 samples
   *
   * Decode
   *
   * 0x1cf6931dfb16c0b1 => 0x1cf6
   * 0x1cf6 ^ 0x185F = 0x04A9
   * 0x04A9 => 0x04A = 74 (dec)
   * 74+1 % 32(atomo_magic_xor) = 11
   * GET atomo_magic_xor[11] = 0xXXXXXXXXXXXXXXXX
   * 0x931dfb16c0b1 ^ 0xXXXXXXXXXXXXXXXX =  0xEF3ED0F7D9EF
   * 0xEF3 ED0F7D9E F  => 0xEF3 - CNT, 0xED0F7D9E - SN, 0xF - key
   *
   *  ***Actual***
   * Button hold-cycle counter (8-bit, from 0 to 0x7F) should DO full cycle or half cycle keeping
   * values like zero 0x1FF08D9924984115 - received data 0x00F7266DB67BEEA0 - inverted data
   * 0x0501FD0000A08300 - decrypted data,
   * where: 0x05 - Button hold-cycle counter (8-bit, from 0 to 0x7F)
   *        0x01FD - Parcel counter (normal 16-bit counter)
   *        0x0000A083 - Serial number (32-bit)
   *        0x0 - Button code (4-bit, 0x0 - #1 left-up; 0x2 - #2 right-up; 0x4 - #3 left-down;  0x6
   * - #4 right-down) 0x0 - Last zero nibble
   * */

  const uint64_t data = (instance->data ^ 0xFFFFFFFFFFFFFFFF) << 4;

  uint8_t pack[8] = {};
  pack[0] = (data >> 56);
  pack[1] = ((data >> 48) & 0xFF);
  pack[2] = ((data >> 40) & 0xFF);
  pack[3] = ((data >> 32) & 0xFF);
  pack[4] = ((data >> 24) & 0xFF);
  pack[5] = ((data >> 16) & 0xFF);
  pack[6] = ((data >> 8) & 0xFF);
  pack[7] = (data & 0xFF);

  atomo_decrypt(pack);

  instance->cnt_2 = pack[0];
  instance->cnt = (uint16_t)pack[1] << 8 | pack[2];
  instance->serial = (uint32_t)(pack[3]) << 24 | pack[4] << 16 | pack[5] << 8 | pack[6];

  uint8_t btn_decode = (pack[7] >> 4);
  if (btn_decode == 0x0) {
    instance->btn = 0x1;
  } else if (btn_decode == 0x2) {
    instance->btn = 0x2;
  } else if (btn_decode == 0x4) {
    instance->btn = 0x3;
  } else if (btn_decode == 0x6) {
    instance->btn = 0x4;
  } else if (btn_decode == 0x0C) {
    instance->btn = 0x5;
  } else if (btn_decode == 0x0E) {
    instance->btn = 0x6;
  }

  uint32_t hi = (uint32_t)pack[0] << 24 | pack[1] << 16 | pack[2] << 8 | pack[3];
  uint32_t lo = (uint32_t)pack[4] << 24 | pack[5] << 16 | pack[6] << 8 | pack[7];
  instance->data_2 = (uint64_t)hi << 32 | lo;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;

  return data;
}

static void atomo_encrypt(uint8_t *buff) {
  uint8_t tmpB = (~buff[0] + 1) & 0x7F;

  uint8_t bitCnt = 8;
  while (bitCnt < 59) {
    if ((tmpB & 0x18) && (((tmpB / 8) & 3) != 3)) {
      tmpB = ((tmpB << 1) & 0xFF) | 1;
    } else {
      tmpB = (tmpB << 1) & 0xFF;
    }

    if (tmpB & 0x80) {
      buff[bitCnt / 8] ^= (0x80 >> (bitCnt & 7));
    }

    bitCnt++;
  }

  buff[0] = (buff[0] ^ 5) & 0x7F;
}

static void atomo_decrypt(uint8_t *buff) {
  buff[0] = (buff[0] ^ 5) & 0x7F;
  uint8_t tmpB = (-buff[0]) & 0x7F;

  uint8_t bitCnt = 8;
  while (bitCnt < 59) {
    if ((tmpB & 0x18) && (((tmpB / 8) & 3) != 3)) {
      tmpB = ((tmpB << 1) & 0xFF) | 1;
    } else {
      tmpB = (tmpB << 1) & 0xFF;
    }

    if (tmpB & 0x80) {
      buff[bitCnt / 8] ^= (0x80 >> (bitCnt & 7));
    }

    bitCnt++;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_came_atomo_rx_t *instance = context;

  esp_err_t status = ESP_OK;
  status = subghz_frame_read(&instance->state.frame, fields);
  if (status != ESP_OK) {
    return status;
  }
  if (instance->state.frame.data_count_bit != TIMING.frame_bits) {
    return ESP_ERR_INVALID_ARG;
  }

  if (!subghz_fields_rewind(fields)) {
    return ESP_ERR_INVALID_ARG;
  }

  uint32_t tmp_counter_mode;
  if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
    s_came_atomo_counter_mode = (uint8_t)tmp_counter_mode;
  } else {
    s_came_atomo_counter_mode = 0;
  }

  return status;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_came_atomo_rx_t *instance = context;
  const uint64_t data = remote_controller(&instance->state.frame);
  uint32_t code_found_hi = data >> 32;
  uint32_t code_found_lo = data & 0x00000000ffffffff;

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:%08lX%08lX\r\n"
                         "Sn:0x%08lX       Btn:%01X\r\n"
                         "Cnt:%04lX\r\n"
                         "Btn_Cnt:0x%02X",

                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         code_found_hi,
                         code_found_lo,
                         instance->state.frame.serial,
                         instance->state.frame.btn,
                         instance->state.frame.cnt,
                         instance->state.frame.cnt_2);
}

const subghz_codec_ops_t g_subghz_came_atomo = {
    .decoder_size = sizeof(subghz_came_atomo_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 1024,
    .repeat = 1,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
