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
// Upstream 4670a4cbe84a, lib/subghz/protocols/somfy_telis.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_SOMFY_TELIS";

static const subghz_timing_t TIMING = {
    .te_short = 640,
    .te_long = 1280,
    .te_delta = 250,
    .frame_bits = 56,
};

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;
  subghz_manchester_state_t manchester_saved_state;
} subghz_somfy_telis_rx_t;

typedef enum {
  SOMFY_TELIS_RESET = 0,
  SOMFY_TELIS_CHECK_PREAMBULA,
  SOMFY_TELIS_FOUND_PREAMBULA,
  SOMFY_TELIS_START_DECODE,
  SOMFY_TELIS_DECODER_DATA,
} subghz_somfy_telis_decoder_step_t;

static bool gen_data(subghz_codec_state_t *instance, uint8_t btn, bool new_remote) {
  // If we doing a clone we will use its data
  uint64_t data = instance->frame.data ^ (instance->frame.data >> 8);
  if (!new_remote) {
    instance->frame.btn = (data >> 44) & 0xF; // ctrl
    btn = instance->frame.btn;
    instance->frame.cnt = (data >> 24) & 0xFFFF; // rolling code
    instance->frame.serial = data & 0xFFFFFF;    // address
  }

  if (instance->frame.saved_button == 0)
    instance->frame.saved_button = btn;

  btn = instance->frame.saved_button;

  if ((instance->frame.cnt + 1) > 0xFFFF) {
    instance->frame.cnt = 0;
  } else {
    instance->frame.cnt += 1;
  }

  uint8_t frame[7];
  if (!new_remote) {
    frame[0] = data >> 48;
  } else {
    frame[0] = 0xA7;
  }
  frame[1] = btn << 4;
  frame[2] = instance->frame.cnt >> 8;
  frame[3] = instance->frame.cnt;
  frame[4] = instance->frame.serial >> 16;
  frame[5] = instance->frame.serial >> 8;
  frame[6] = instance->frame.serial;

  uint8_t checksum = 0;
  for (uint8_t i = 0; i < 7; i++) {
    checksum = checksum ^ frame[i] ^ (frame[i] >> 4);
  }
  checksum &= 0xF;

  frame[1] |= checksum;

  for (uint8_t i = 1; i < 7; i++) {
    frame[i] ^= frame[i - 1];
  }
  data = 0;
  for (uint8_t i = 0; i < 7; ++i) {
    data <<= 8;
    data |= frame[i];
  }
  instance->frame.data = data;
  return true;
}

static bool build_waveform(subghz_codec_state_t *instance, uint8_t btn) {
  // Gen new key
  if (!gen_data(instance, btn, false)) {
    return false;
  }

  size_t index = 0;

  // Wake up
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)9415);   // 1
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)89565); // 0
  // Hardware sync
  for (uint8_t i = 0; i < 2; ++i) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 4);  // 1
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 4); // 0
  }
  // Software sync
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)4550);             // 1
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      if (instance->tx.upload[index - 1].level == SUBGHZ_PULSE_LOW) {
        instance->tx.upload[index - 1].duration *= 2;                                      // 00
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short); // 1
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);  // 1
      }
    } else {
      if (instance->tx.upload[index - 1].level == SUBGHZ_PULSE_HIGH) {
        instance->tx.upload[index - 1].duration *= 2;                                       // 11
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
      } else {
        instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);  // 1
        instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
      }
    }
  }

  // Inter-frame silence
  if (instance->tx.upload[index - 1].level == SUBGHZ_PULSE_LOW) {
    instance->tx.upload[index - 1].duration += (uint32_t)30415;
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)30415);
  }

  // Retransmission
  for (uint8_t i = 0; i < 2; i++) {
    // Hardware sync
    for (uint8_t i = 0; i < 7; ++i) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 4);  // 1
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 4); // 0
    }
    // Software sync
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)4550);             // 1
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0

    for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
      if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
        if (instance->tx.upload[index - 1].level == SUBGHZ_PULSE_LOW) {
          instance->tx.upload[index - 1].duration *= 2;                                      // 00
          instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short); // 1
        } else {
          instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
          instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);  // 1
        }
      } else {
        if (instance->tx.upload[index - 1].level == SUBGHZ_PULSE_HIGH) {
          instance->tx.upload[index - 1].duration *= 2;                                       // 11
          instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
        } else {
          instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);  // 1
          instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
        }
      }
    }

    // Inter-frame silence
    if (instance->tx.upload[index - 1].level == SUBGHZ_PULSE_LOW) {
      instance->tx.upload[index - 1].duration += (uint32_t)30415;
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)30415);
    }
  }

  size_t size_upload = index;

  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    // The upload is sized for exactly this bit count, and the bit loop counter is a
    // uint8_t - a key file carrying any other Bit value walks off the buffer
    if (ESP_OK != subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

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
  subghz_somfy_telis_rx_t *instance = context;
  instance->state.rx.parser_step = SOMFY_TELIS_RESET;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static uint8_t compute_crc(uint64_t data) {
  uint8_t crc = 0;
  data &= 0xFFF0FFFFFFFFFF;
  for (uint8_t i = 0; i < 56; i += 8) {
    crc = crc ^ data >> i ^ (data >> (i + 4));
  }
  return crc & 0xf;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_somfy_telis_rx_t *instance = context;

  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;
  switch (instance->state.rx.parser_step) {
    case SOMFY_TELIS_RESET:
      if ((level) && DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta * 4) {
        instance->state.rx.parser_step = SOMFY_TELIS_FOUND_PREAMBULA;
        instance->header_count++;
      }
      break;
    case SOMFY_TELIS_FOUND_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta * 4)) {
        instance->state.rx.parser_step = SOMFY_TELIS_CHECK_PREAMBULA;
      } else {
        instance->header_count = 0;
        instance->state.rx.parser_step = SOMFY_TELIS_RESET;
      }
      break;
    case SOMFY_TELIS_CHECK_PREAMBULA:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta * 4) {
          instance->state.rx.parser_step = SOMFY_TELIS_FOUND_PREAMBULA;
          instance->header_count++;
        } else if ((instance->header_count > 1) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 7) < TIMING.te_delta * 4)) {
          instance->state.rx.parser_step = SOMFY_TELIS_DECODER_DATA;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->header_count = 0;
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_RESET,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_LONG_HIGH,
                                    &instance->manchester_saved_state,
                                    NULL);
        }
      }

      break;

    case SOMFY_TELIS_DECODER_DATA:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
        } else if (duration >= (TIMING.te_long + TIMING.te_delta)) {
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            // check crc
            uint64_t data_tmp =
                instance->state.rx.decode_data ^ (instance->state.rx.decode_data >> 8);
            if (((data_tmp >> 40) & 0xF) == compute_crc(data_tmp)) {
              instance->state.frame.data = instance->state.rx.decode_data;
              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

              subghz_codec_emit(&instance->state);
            }
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_RESET,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_LONG_HIGH,
                                    &instance->manchester_saved_state,
                                    NULL);
          instance->state.rx.parser_step = SOMFY_TELIS_RESET;
        } else {
          instance->state.rx.parser_step = SOMFY_TELIS_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = SOMFY_TELIS_RESET;
        }
      }
      if (event != SUBGHZ_MANCHESTER_EVENT_RESET) {
        bool data;
        bool data_ok = subghz_manchester_advance(
            instance->manchester_saved_state, event, &instance->manchester_saved_state, &data);

        if (data_ok) {
          instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | data;
          instance->state.rx.decode_count_bit++;
        }
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  // https://pushstack.wordpress.com/somfy-rts-protocol/
  /*
   *                                                  604 us
   *                                                  /
   *  | 2416us | 2416us | 2416us | 2416us | 4550 us |  | 67648 us |  30415 us  |
   *
   *  +--------+        +--------+        +---...---+
   *  +        +--------+        +--------+         +--+XXXX...XXX+-----...-----
   *
   *  |              hw. sync.            |   soft.    |          | Inter-frame
   *  |                                   |   sync.    |   data   |     gap
   *
   *
   *     encrypt              |           decrypt
   *
   *  package 56 bit    cnt    key  btn|crc    cnt     serial
   *  0xA7232323312222 - 0   => A7    8 0   | 00 00 | 12 13 00
   *  0xA7222223312222 - 1   => A7    8 5   | 00 01 | 12 13 00
   *  0xA7212123312222 - 2   => A7    8 6   | 00 02 | 12 13 00
   *
   * Key: “Encryption Key”, Most significant 4-bit are always 0xA, Least Significant bits is
   *      a linear counter. In the Smoove Origin this counter is increased together with the
   *      rolling code. But leaving this on a constant value also works. Gerardwr notes that
   *      for some other types of remotes the MSB is not constant.
   * Btn: 4-bit Control codes, this indicates the button that is pressed
   * CRC: 4-bit Checksum.
   * Ctn: 16-bit rolling code (big-endian) increased with every button press.
   * Serial: 24-bit identifier of sending device (little-endian)
   *
   *
   *      Decrypt
   *
   *      uint8_t frame[7];
   *      for (i=1; i < 7; i++) {
   *          frame[i] = frame[i] ^ frame[i-1];
   *      }
   *      or
   *      uint64 Decrypt = frame ^ (frame>>8);
   *
   *      Btn
   *
   *     Value  Button(s)       Description
   *      0x1     My          Stop or move to favourite position
   *      0x2     Up          Move up
   *      0x3     My + Up     Set upper motor limit in initial programming mode
   *      0x4     Down        Move down
   *      0x5     My + Down   Set lower motor limit in initial programming mode
   *      0x6     Up + Down   Change motor limit and initial programming mode
   *      0x8     Prog        Used for (de-)registering remotes, see below
   *      0x9     Sun + Flag  Enable sun and wind detector (SUN and FLAG symbol on the Telis Soliris
   * RC) 0xA     Flag        Disable sun detector (FLAG symbol on the Telis Soliris RC)
   *
   *      CRC
   *
   *      uint8_t frame[7];
   *      for (i=0; i < 7; i++) {
   *          cksum = cksum ^ frame[i] ^ (frame[i] >> 4);
   *      }
   *      cksum = cksum & 0xf;
   *
   */

  uint64_t data = instance->data ^ (instance->data >> 8);
  instance->btn = (data >> 44) & 0xF;    // ctrl
  instance->cnt = (data >> 24) & 0xFFFF; // rolling code
  instance->serial = data & 0xFFFFFF;    // address
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static const char *get_name_button(uint8_t btn) {
  const char *name_btn[16] = {"Unknown",
                              "My",
                              "Up",
                              "My+Up",
                              "Down",
                              "My+Down",
                              "Up+Down",
                              "0x07",
                              "Prog",
                              "Sun+Flag",
                              "Flag",
                              "0x0B",
                              "0x0C",
                              "0x0D",
                              "0x0E",
                              "0x0F"};
  return btn <= 0xf ? name_btn[btn] : name_btn[0];
}

static void describe(void *context, subghz_text_t *output) {
  subghz_somfy_telis_rx_t *instance = context;

  check_remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Sn:0x%06lX \r\n"
                         "Cnt:%04lX\r\n"
                         "Btn:%X - %s\r\n",

                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)instance->state.frame.data,
                         instance->state.frame.serial,
                         instance->state.frame.cnt,
                         instance->state.frame.btn,
                         get_name_button(instance->state.frame.btn));
}

const subghz_codec_ops_t g_subghz_somfy_telis = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_somfy_telis_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 512,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
