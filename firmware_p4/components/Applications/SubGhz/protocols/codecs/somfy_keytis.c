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
// Upstream 4670a4cbe84a, lib/subghz/protocols/somfy_keytis.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_SOMFY_KEYTIS";

static const subghz_timing_t TIMING = {
    .te_short = 640,
    .te_long = 1280,
    .te_delta = 250,
    .frame_bits = 80,
};

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;
  subghz_manchester_state_t manchester_saved_state;
} subghz_somfy_keytis_rx_t;

typedef enum {
  SOMFY_KEYTIS_RESET = 0,
  SOMFY_KEYTIS_CHECK_PREAMBULA,
  SOMFY_KEYTIS_FOUND_PREAMBULA,
  SOMFY_KEYTIS_START_DECODE,
  SOMFY_KEYTIS_DECODER_DATA,
} subghz_somfy_keytis_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance);

static void reset(void *context) {
  subghz_somfy_keytis_rx_t *instance = context;
  instance->state.rx.parser_step = SOMFY_KEYTIS_RESET;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static bool gen_data(subghz_codec_state_t *instance, uint8_t btn) {
  // instance->frame.btn = (data >> 48) & 0xF;
  // instance->frame.cnt = (data >> 24) & 0xFFFF;
  // instance->frame.serial = data & 0xFFFFFF;

  if (instance->frame.saved_button == 0)
    instance->frame.saved_button = btn;

  btn = instance->frame.saved_button;

  if ((instance->frame.cnt + 1) > 0xFFFF) {
    instance->frame.cnt = 0;
  } else {
    instance->frame.cnt += 1;
  }

  uint8_t frame[10];
  frame[0] = (0xA << 4) | btn;
  frame[1] = 0xF << 4;
  frame[2] = instance->frame.cnt >> 8;
  frame[3] = instance->frame.cnt;
  frame[4] = instance->frame.serial >> 16;
  frame[5] = instance->frame.serial >> 8;
  frame[6] = instance->frame.serial;
  frame[7] = 0xC4;
  frame[8] = 0x00;
  frame[9] = 0x19;

  uint8_t checksum = 0;
  for (uint8_t i = 0; i < 7; i++) {
    checksum = checksum ^ frame[i] ^ (frame[i] >> 4);
  }
  checksum &= 0xF;

  frame[1] |= checksum;

  for (uint8_t i = 1; i < 7; i++) {
    frame[i] ^= frame[i - 1];
  }
  uint64_t data = 0;
  for (uint8_t i = 0; i < 7; ++i) {
    data <<= 8;
    data |= frame[i];
  }
  instance->frame.data = data;
  data = 0;
  for (uint8_t i = 7; i < 10; ++i) {
    data <<= 8;
    data |= frame[i];
  }
  instance->frame.seed = data;
  return true;
}

static bool build_waveform(subghz_codec_state_t *instance, uint8_t btn) {
  // Gen new key
  if (!gen_data(instance, btn)) {
    return false;
  }

  size_t index = 0;

  // Wake up
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)9415);   // 1
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)89565); // 0
  // Hardware sync
  for (uint8_t i = 0; i < 12; ++i) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 4);  // 1
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 4); // 0
  }
  // Software sync
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)4550);             // 1
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0

  for (uint8_t i = instance->frame.data_count_bit - 24; i > 0; i--) {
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

  for (uint8_t i = 24; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.seed, i - 1)) {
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
    instance->tx.upload[index - 1].duration += (uint32_t)TIMING.te_short * 3;
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);
  }

  for (uint8_t i = 0; i < 2; ++i) {
    // Hardware sync
    for (uint8_t i = 0; i < 6; ++i) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 4);  // 1
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 4); // 0
    }
    // Software sync
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)4550);             // 1
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0

    for (uint8_t i = instance->frame.data_count_bit - 24; i > 0; i--) {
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

    for (uint8_t i = 24; i > 0; i--) {
      if (SUBGHZ_BIT(instance->frame.seed, i - 1)) {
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
      instance->tx.upload[index - 1].duration += (uint32_t)TIMING.te_short * 3;
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);
    }
  }

  // Inter-frame silence
  instance->tx.upload[index - 1].duration += (uint32_t)30415 - (uint32_t)TIMING.te_short * 3;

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

    check_remote_controller(&instance->frame);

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

static uint8_t compute_crc(uint64_t data) {
  uint8_t crc = 0;
  data &= 0xFFF0FFFFFFFFFF;
  for (uint8_t i = 0; i < 56; i += 8) {
    crc = crc ^ data >> i ^ (data >> (i + 4));
  }
  return crc & 0xf;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_somfy_keytis_rx_t *instance = context;

  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;
  switch (instance->state.rx.parser_step) {
    case SOMFY_KEYTIS_RESET:
      if ((level) && DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta * 4) {
        instance->state.rx.parser_step = SOMFY_KEYTIS_FOUND_PREAMBULA;
        instance->header_count++;
      }
      break;
    case SOMFY_KEYTIS_FOUND_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta * 4)) {
        instance->state.rx.parser_step = SOMFY_KEYTIS_CHECK_PREAMBULA;
      } else {
        instance->header_count = 0;
        instance->state.rx.parser_step = SOMFY_KEYTIS_RESET;
      }
      break;
    case SOMFY_KEYTIS_CHECK_PREAMBULA:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta * 4) {
          instance->state.rx.parser_step = SOMFY_KEYTIS_FOUND_PREAMBULA;
          instance->header_count++;
        } else if ((instance->header_count > 1) &&
                   (DURATION_DIFF(duration, TIMING.te_short * 7) < TIMING.te_delta * 4)) {
          instance->state.rx.parser_step = SOMFY_KEYTIS_DECODER_DATA;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->state.frame.seed = 0;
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

    case SOMFY_KEYTIS_DECODER_DATA:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
        } else if (duration >= (TIMING.te_long + TIMING.te_delta)) {
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            // check crc
            uint64_t data_tmp = instance->state.frame.data ^ (instance->state.frame.data >> 8);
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
          instance->state.rx.parser_step = SOMFY_KEYTIS_RESET;
        } else {
          instance->state.rx.parser_step = SOMFY_KEYTIS_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = SOMFY_KEYTIS_RESET;
        }
      }
      if (event != SUBGHZ_MANCHESTER_EVENT_RESET) {
        bool data;
        bool data_ok = subghz_manchester_advance(
            instance->manchester_saved_state, event, &instance->manchester_saved_state, &data);

        if (data_ok) {
          if (instance->state.rx.decode_count_bit < 56) {
            instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | data;
          } else {
            instance->state.frame.seed = (instance->state.frame.seed << 1) | data;
          }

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
   *  | 2416us | 2416us | 2416us | 2416us | 4550 us |  |
   *
   *  +--------+        +--------+        +---...---+
   *  +        +--------+        +--------+         +--+XXXX...XXX+
   *
   *  |              hw. sync.            |   soft.    |          |
   *  |                                   |   sync.    |   data   |
   *
   *
   *     encrypt              |           decrypt
   *
   *  package 80 bit   pdc      key btn   crc cnt serial
   *
   * 0xA453537C4B9855 C40019 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 C80026 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 CC0033 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 D00049 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 D4005C => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 D80063 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 DC0076 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 E00086 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 E40093 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 E800AC => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 EC00B9 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 F000C3 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 F400D6 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 F800E9 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 FC00FC => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 FC0102 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 FC0113 => 0xA  4  F  7 002F 37D3CD
   * 0xA453537C4B9855 FC0120 => 0xA  4  F  7 002F 37D3CD
   * ..........
   * 0xA453537C4B9855 FC048F => 0xA  4  F  7 002F 37D3CD
   *
   * Pdc: "Press Duration Counter" the total delay of the button is sent 72 parcels,
   *            pdc          cnt4b           cnt8b  pdc_crc
   *           C40019	 =>	 11 0001 00 0000 00000001 1001
   *           C80026  =>  11 0010 00 0000 00000010 0110
   *           CC0033  =>  11 0011 00 0000 00000011 0011
   *           D00049  =>  11 0100 00 0000 00000100 1001
   *           D4005C  =>  11 0101 00 0000 00000101 1100
   *           D80063  =>  11 0110 00 0000 00000110 0011
   *           DC0076  =>  11 0111 00 0000 00000111 0110
   *           E00086  =>  11 1000 00 0000 00001000 0110
   *           E40093  =>  11 1001 00 0000 00001001 0011
   *           E800AC  =>  11 1010 00 0000 00001010 1100
   *           EC00B9  =>  11 1011 00 0000 00001011 1001
   *           F000C3  =>  11 1100 00 0000 00001100 0011
   *           F400D6  =>  11 1101 00 0000 00001101 0110
   *           F800E9  =>  11 1110 00 0000 00001110 1001
   *           FC00FC  =>  11 1111 00 0000 00001111 1100
   *           FC0102  =>  11 1111 00 0000 00010000 0010
   *           FC0113  =>  11 1111 00 0000 00010001 0011
   *           FC0120  =>  11 1111 00 0000 00010010 0000
   *
   *           Cnt4b: 4-bit counter changes from 1 to 15 then always equals 15
   *           Cnt8b: 8-bit counter changes from 1 to 72 (0x48)
   *           Ppdc_crc:
   *                  uint8_t crc=0;
   *                  for (i=4; i<24; i+=4){
   *                      crc ^=(pdc>>i);
   *                  }
   *                  return crc;
   *               example: crc = 1^0^0^4^C = 9
   *           11, 00, 0000: const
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
   *      CRC
   *
   *      uint8_t frame[7];
   *      for (i=0; i < 7; i++) {
   *          crc = crc ^ frame[i] ^ (frame[i] >> 4);
   *      }
   *      crc = crc & 0xf;
   *
   */

  uint64_t data = instance->data ^ (instance->data >> 8);
  instance->btn = (data >> 48) & 0xF;
  instance->cnt = (data >> 24) & 0xFFFF;
  instance->serial = data & 0xFFFFFF;
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static const char *get_name_button(uint8_t btn) {
  const char *name_btn[0x10] = {"Unknown",
                                "0x01",
                                "0x02",
                                "Prog",
                                "Key_1",
                                "0x05",
                                "0x06",
                                "0x07",
                                "0x08",
                                "0x09",
                                "0x0A",
                                "0x0B",
                                "0x0C",
                                "0x0D",
                                "0x0E",
                                "0x0F"};
  return btn <= 0xf ? name_btn[btn] : name_btn[0];
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_somfy_keytis_rx_t *instance = context;
  esp_err_t ret = subghz_frame_write(&instance->state.frame, fields);
  if ((ret == ESP_OK) &&
      !subghz_fields_write_uint32(fields, "Duration_Counter", &instance->state.frame.seed, 1)) {
    ret = ESP_ERR_INVALID_ARG;
  }
  return ret;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_somfy_keytis_rx_t *instance = context;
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
    if (!subghz_fields_read_uint32(
            fields, "Duration_Counter", (uint32_t *)&instance->state.frame.seed, 1)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
  } while (false);

  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_somfy_keytis_rx_t *instance = context;

  check_remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "%lX%08lX%06lX\r\n"
                         "Sn:0x%06lX \r\n"
                         "Cnt:%04lX\r\n"
                         "Btn:%X - %s\r\n",

                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)instance->state.frame.data,
                         instance->state.frame.seed,
                         instance->state.frame.serial,
                         instance->state.frame.cnt,
                         instance->state.frame.btn,
                         get_name_button(instance->state.frame.btn));
}

const subghz_codec_ops_t g_subghz_somfy_keytis = {
    .decoder_size = sizeof(subghz_somfy_keytis_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 560,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
