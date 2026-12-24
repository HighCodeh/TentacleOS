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
// Upstream 4670a4cbe84a, lib/subghz/protocols/magellan.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_MAGELLAN";

static const subghz_timing_t TIMING = {
    .te_short = 200,
    .te_long = 400,
    .te_delta = 100,
    .frame_bits = 32,
};

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;
} subghz_magellan_rx_t;

typedef enum {
  MAGELLAN_RESET = 0,
  MAGELLAN_CHECK_PREAMBULA,
  MAGELLAN_FOUND_PREAMBULA,
  MAGELLAN_SAVE_DURATION,
  MAGELLAN_CHECK_DURATION,
} subghz_magellan_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 4);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
  for (uint8_t i = 0; i < 12; i++) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
  }
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long * 3);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 100);

  instance->tx.size_upload = index;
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

    if (!build_waveform(instance)) {
      instance->tx.front = 0; // reset before start
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static uint8_t crc8(uint8_t *data, size_t len) {
  uint8_t crc = 0x00;
  size_t i, j;
  for (i = 0; i < len; i++) {
    crc ^= data[i];
    for (j = 0; j < 8; j++) {
      if ((crc & 0x80) != 0)
        crc = (uint8_t)((crc << 1) ^ 0x31);
      else
        crc <<= 1;
    }
  }
  return crc;
}

static bool check_crc(subghz_magellan_rx_t *instance) {
  uint8_t data[3] = {instance->state.rx.decode_data >> 24,
                     instance->state.rx.decode_data >> 16,
                     instance->state.rx.decode_data >> 8};
  return (instance->state.rx.decode_data & 0xFF) == crc8(data, sizeof(data));
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_magellan_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case MAGELLAN_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->state.rx.parser_step = MAGELLAN_CHECK_PREAMBULA;
        instance->state.rx.te_last = duration;
        instance->header_count = 0;
      }
      break;

    case MAGELLAN_CHECK_PREAMBULA:
      if (level) {
        instance->state.rx.te_last = duration;
      } else {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          // Found header
          instance->header_count++;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2) &&
                   (instance->header_count > 10)) {
          instance->state.rx.parser_step = MAGELLAN_FOUND_PREAMBULA;
        } else {
          instance->state.rx.parser_step = MAGELLAN_RESET;
        }
      }
      break;

    case MAGELLAN_FOUND_PREAMBULA:
      if (level) {
        instance->state.rx.te_last = duration;
      } else {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 6) <
             TIMING.te_delta * 3) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2)) {
          instance->state.rx.parser_step = MAGELLAN_SAVE_DURATION;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
        } else {
          instance->state.rx.parser_step = MAGELLAN_RESET;
        }
      }
      break;

    case MAGELLAN_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = MAGELLAN_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = MAGELLAN_RESET;
      }
      break;

    case MAGELLAN_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = MAGELLAN_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = MAGELLAN_SAVE_DURATION;
        } else if (duration >= (TIMING.te_long * 3)) {
          // Found stop bit
          if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) && check_crc(instance)) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->state.rx.parser_step = MAGELLAN_RESET;
        } else {
          instance->state.rx.parser_step = MAGELLAN_RESET;
        }
      } else {
        instance->state.rx.parser_step = MAGELLAN_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance) {
  /*
   *   package 32b            data 24b           CRC8
   *   0x037AE4828 => 001101111010111001001000 00101000
   *
   *   0x037AE48 (flipped in reverse bit sequence) => 0x1275EC
   *
   *   0x1275EC =>  0x12-event codes, 0x75EC-serial (dec 117236)
   *
   * Event codes consist of two parts:
   * - The upper nibble (bits 7-4) represents the event type:
   *     - 0x00: Nothing
   *     - 0x01: Door
   *     - 0x02: Motion
   *     - 0x03: Smoke Alarm
   *     - 0x04: REM1
   *     - 0x05: REM1 with subtype Off1
   *     - 0x06: REM2
   *     - 0x07: REM2 with subtype Off1
   *     - Others: Unknown
   * - The lower nibble (bits 3-0) represents the event subtype, which varies based on the model
   * type:
   *     - If the model type is greater than 0x03 (e.g., REM1 or REM2):
   *         - 0x00: Arm1
   *         - 0x01: Btn1
   *         - 0x02: Btn2
   *         - 0x03: Btn3
   *         - 0x08: Reset
   *         - 0x09: LowBatt
   *         - 0x0A: BattOk
   *         - 0x0B: Learn
   *         - Others: Unknown
   *     - Otherwise:
   *         - 0x00: Sealed
   *         - 0x01: Alarm
   *         - 0x02: Tamper
   *         - 0x03: Alarm + Tamper
   *         - 0x08: Reset
   *         - 0x09: LowBatt
   *         - 0x0A: BattOk
   *         - 0x0B: Learn
   *         - Others: Unknown
   *
   */
  uint64_t data_rev = subghz_bits_reverse_key(instance->data >> 8, 24);
  instance->serial = data_rev & 0xFFFF;
  instance->btn = (data_rev >> 16) & 0xFF;
}

static void get_event_serialize(uint8_t event, subghz_text_t *output) {
  const char *event_type;
  const char *event_subtype;

  switch ((event >> 4) & 0x0F) {
    case 0x00:
      event_type = "Nothing";
      break;
    case 0x01:
      event_type = "Door";
      break;
    case 0x02:
      event_type = "Motion";
      break;
    case 0x03:
      event_type = "Smoke Alarm";
      break;
    case 0x04:
      event_type = "REM1";
      break;
    case 0x05:
      event_type = "REM1";
      event_subtype = "Off1";
      subghz_text_cat_printf(output, "%s - %s", event_type, event_subtype);
      return;
    case 0x06:
      event_type = "REM2";
      event_subtype = "Off1";
      subghz_text_cat_printf(output, "%s - %s", event_type, event_subtype);
      return;
    default:
      event_type = "Unknown";
      break;
  }

  switch (event & 0x0F) {
    case 0x00:
      event_subtype = (((event >> 4) & 0x0F) > 0x03) ? "Arm1" : "Sealed";
      break;
    case 0x01:
      event_subtype = (((event >> 4) & 0x0F) > 0x03) ? "Btn1" : "Alarm";
      break;
    case 0x02:
      event_subtype = (((event >> 4) & 0x0F) > 0x03) ? "Btn2" : "Tamper";
      break;
    case 0x03:
      event_subtype = (((event >> 4) & 0x0F) > 0x03) ? "Btn3" : "Alarm + Tamper";
      break;
    case 0x08:
      event_subtype = "Reset";
      break;
    case 0x09:
      event_subtype = "LowBatt";
      break;
    case 0x0A:
      event_subtype = "BattOk";
      break;
    case 0x0B:
      event_subtype = "Learn";
      break;
    default:
      event_subtype = "Unknown";
      break;
  }

  subghz_text_cat_printf(output, "%s - %s", event_type, event_subtype);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_magellan_rx_t *instance = context;
  check_remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%08lX\r\n"
                         "Sn:%03ld%03ld, Event:0x%02X\r\n"
                         "Stat:",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF),
                         (instance->state.frame.serial >> 8) & 0xFF,
                         instance->state.frame.serial & 0xFF,
                         instance->state.frame.btn);

  get_event_serialize(instance->state.frame.btn, output);
}

const subghz_codec_ops_t g_subghz_magellan = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_magellan_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
