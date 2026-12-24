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
// Upstream 4670a4cbe84a, lib/subghz/protocols/honeywell.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HONEYWELL";

// Created by HTotoo 2023-10-30
// Got a lot of help from LiQuiDz.
// Protocol decoding help from:
// https://github.com/merbanan/rtl_433/blob/master/src/devices/honeywell.c
// Fixes and style changes to use similar codebase as other protocols by @xMasterX 2025-10

/*
64 bit packets, repeated multiple times per open/close event.

Protocol whitepaper: "DEFCON 22: Home Insecurity" by Logan Lamb.

Data layout:

  PP PP C IIIII EE SS SS

- P: 16bit Preamble and sync bit (always ff fe)
- C: 4bit Channel
- I: 20bit Device serial number / or counter value
- E: 8bit Event, where 0x80 = Open/Close, 0x04 = Heartbeat / or id
- S: 16bit CRC
*/

static const subghz_timing_t TIMING = {
    .te_long = 280,
    .te_short = 143,
    .te_delta = 51,
    .frame_bits = 64,
};

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
} subghz_honeywell_rx_t;

static void rx_addbit(void *context, bool data);

static uint16_t
crc16(uint8_t const message[], unsigned nBytes, uint16_t polynomial, uint16_t init) {
  uint16_t remainder = init;
  unsigned byte, bit;

  for (byte = 0; byte < nBytes; ++byte) {
    remainder ^= message[byte] << 8;
    for (bit = 0; bit < 8; ++bit) {
      if (remainder & 0x8000) {
        remainder = (remainder << 1) ^ polynomial;
      } else {
        remainder = (remainder << 1);
      }
    }
  }
  return remainder;
}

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
      subghz_workspace_fault();
      break;
  }
  return subghz_pulse_make(data.level, data.duration);
}

static void build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;

  subghz_manchester_encoder_state_t enc_state;
  subghz_manchester_encoder_reset(&enc_state);
  subghz_manchester_encoder_result_t result;

  for (uint8_t i = 63; i > 0; i--) {
    if (!subghz_manchester_encoder_advance(
            &enc_state, SUBGHZ_BIT(instance->frame.data, i - 1), &result)) {
      instance->tx.upload[index++] = tx_add_duration_to_upload(result);
      subghz_manchester_encoder_advance(
          &enc_state, SUBGHZ_BIT(instance->frame.data, i - 1), &result);
    }
    instance->tx.upload[index++] = tx_add_duration_to_upload(result);
  }
  instance->tx.upload[index] =
      tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));
  if (subghz_pulse_high(instance->tx.upload[index])) {
    index++;
  }
  // Send delay
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 300);

  instance->tx.size_upload = index;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->frame, fields)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    build_waveform(instance);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    instance->tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

static void reset(void *context) {
  subghz_honeywell_rx_t *instance = context;
  instance->state.rx.decode_data = 0;
  instance->state.rx.decode_count_bit = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_honeywell_rx_t *instance = context;

  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;
  if (!level) {
    if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
      event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
    } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2) {
      event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
    }
  } else {
    if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
      event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
    } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2) {
      event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
    }
  }
  if (event != SUBGHZ_MANCHESTER_EVENT_RESET) {
    bool data;
    bool data_ok = subghz_manchester_advance(
        instance->manchester_saved_state, event, &instance->manchester_saved_state, &data);
    if (data_ok) {
      rx_addbit(instance, data);
    }
  } else {
    instance->state.rx.decode_data = 0;
    instance->state.rx.decode_count_bit = 0;
  }
}

static void rx_addbit(void *context, bool data) {
  subghz_honeywell_rx_t *instance = context;
  instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | data;
  instance->state.rx.decode_count_bit++;

  if (instance->state.rx.decode_count_bit < 62) {
    return;
  }

  uint16_t preamble = (instance->state.rx.decode_data >> 48) & 0xFFFF;

  if (preamble == 0b0011111111111110 || preamble == 0b0111111111111110 ||
      preamble == 0b1111111111111110) {
    uint8_t datatocrc[4];
    datatocrc[0] = (instance->state.rx.decode_data >> 40) & 0xFF;
    datatocrc[1] = (instance->state.rx.decode_data >> 32) & 0xFF;
    datatocrc[2] = (instance->state.rx.decode_data >> 24) & 0xFF;
    datatocrc[3] = (instance->state.rx.decode_data >> 16) & 0xFF;
    uint8_t channel = (instance->state.rx.decode_data >> 44) & 0xF;
    uint16_t crc_calc = 0;
    if (channel == 0x2 || channel == 0x4 || channel == 0xA) {
      // 2GIG brand
      crc_calc = crc16(datatocrc, 4, 0x8050, 0);
    } else if (channel == 0x8) {
      crc_calc = crc16(datatocrc, 4, 0x8005, 0);
    } else {
      instance->state.rx.decode_data = 0;
      instance->state.rx.decode_count_bit = 0;
      return;
    }
    uint16_t crc = instance->state.rx.decode_data & 0xFFFF;
    if (crc == crc_calc) {
      // Removing possible artifacts from higher bits and setting header to FF FE
      instance->state.frame.data =
          ((((((0xFF << 16) | ((instance->state.rx.decode_data >> 40) & 0xFFFF)) << 16) |
             ((instance->state.rx.decode_data >> 24) & 0xFFFF))
            << 16) |
           ((instance->state.rx.decode_data >> 8) & 0xFFFF))
              << 8 |
          (instance->state.rx.decode_data & 0xFF);
      instance->state.frame.data_count_bit = 64;
      subghz_codec_emit(&instance->state);
      instance->state.rx.decode_data = 0;
      instance->state.rx.decode_count_bit = 0;
    } else {
      instance->state.rx.decode_data = 0;
      instance->state.rx.decode_count_bit = 0;
      return;
    }
  } else if (instance->state.rx.decode_count_bit >= 64) {
    instance->state.rx.decode_data = 0;
    instance->state.rx.decode_count_bit = 0;
    return;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_honeywell_rx_t *instance = context;

  esp_err_t res = ESP_ERR_INVALID_ARG;
  res = subghz_frame_read(&instance->state.frame, fields);
  if (res != ESP_OK) {
    return res;
  }

  if (instance->state.frame.data_count_bit != 64) {
    if (instance->state.frame.data_count_bit < 62) {
      return ESP_ERR_INVALID_ARG;
    }
    // Removing possible artifacts from higher bits and setting header to FF FE
    instance->state.frame.data =
        ((((((0xFF << 16) | ((instance->state.frame.data >> 40) & 0xFFFF)) << 16) |
           ((instance->state.frame.data >> 24) & 0xFFFF))
          << 16) |
         ((instance->state.frame.data >> 8) & 0xFFFF))
            << 8 |
        (instance->state.frame.data & 0xFF);
    instance->state.frame.data_count_bit = 64;
  }

  return res;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_honeywell_rx_t *instance = context;

  uint32_t code_found_hi = instance->state.frame.data >> 32;
  uint32_t code_found_lo = instance->state.frame.data & 0x00000000ffffffff;

  instance->state.frame.serial = (instance->state.frame.data >> 24) & 0xFFFFF;
  uint8_t sensor_status = (instance->state.frame.data >> 16) & 0xFF;

  uint8_t channel = (instance->state.frame.data >> 44) & 0xF;
  uint8_t contact = (sensor_status & 0x80) >> 7;
  uint8_t tamper = (sensor_status & 0x40) >> 6;
  uint8_t reed = (sensor_status & 0x20) >> 5;
  uint8_t alarm = (sensor_status & 0x10) >> 4;
  uint8_t battery_low = (sensor_status & 0x08) >> 3;
  uint8_t heartbeat = (sensor_status & 0x04) >> 2;

  subghz_text_cat_printf(output,
                         "%s\r\n%dbit  "
                         "Sn:%07lu  Ch:%u\r\n"
                         "LowBat:%d  HB: %d  Cont: %s\r\n"
                         "Key:%08lX%08lX\r\n"
                         "State: L1:%u  L2:%u  L3:%u  L4:%u",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         instance->state.frame.serial,
                         channel,
                         battery_low,
                         heartbeat,
                         contact ? "open" : "closed",
                         code_found_hi,
                         code_found_lo,
                         contact,
                         reed,
                         alarm,
                         tamper);
}

const subghz_codec_ops_t g_subghz_honeywell = {
    .decoder_size = sizeof(subghz_honeywell_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 64 * 2 + 10,
    .repeat = 4,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
