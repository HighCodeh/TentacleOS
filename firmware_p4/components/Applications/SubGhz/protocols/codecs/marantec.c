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
// Upstream 4670a4cbe84a, lib/subghz/protocols/marantec.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_MARANTEC";

static const subghz_timing_t TIMING = {
    .te_short = 1000,
    .te_long = 2000,
    .te_delta = 200,
    .frame_bits = 49,
};

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
  uint16_t header_count;
} subghz_marantec_rx_t;

typedef enum {
  MARANTEC_RESET = 0,
  MARANTEC_DECODER_FOUND_HEADER,
  MARANTEC_DECODER_DATA,
} subghz_marantec_decoder_step_t;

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

  if (!subghz_manchester_encoder_advance(
          &enc_state,
          SUBGHZ_BIT(instance->frame.data, instance->frame.data_count_bit - 1),
          &result)) {
    instance->tx.upload[index++] = tx_add_duration_to_upload(result);
    subghz_manchester_encoder_advance(
        &enc_state, SUBGHZ_BIT(instance->frame.data, instance->frame.data_count_bit - 1), &result);
  }
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 5);

  for (uint8_t i = instance->frame.data_count_bit - 1; i > 0; i--) {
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
  instance->tx.size_upload = index;
}

static uint8_t crc8(uint8_t *data, size_t len) {
  uint8_t crc = 0x01;
  size_t i, j;
  for (i = 0; i < len; i++) {
    crc ^= data[i];
    for (j = 0; j < 8; j++) {
      if ((crc & 0x80) != 0)
        crc = (uint8_t)((crc << 1) ^ 0x1D);
      else
        crc <<= 1;
    }
  }
  return crc;
}

static void remote_controller(subghz_frame_t *instance) {
  // Key samples
  // 1307EDF6486C5 = 000 100110000 01111110110111110110 0100 10000110 11000101
  // 1303EFAFD8683 = 000 100110000 00111110111110101111 1101 10000110 10000011

  // From unittests
  // 1300710DF869F

  // const serial button serial crc
  // 130   7EDF6  4      86     C5
  // 130   3EFAF  D      86     83
  // 130   0710D  F      86     9F

  instance->btn = (instance->data >> 16) & 0xF;
  instance->serial = ((instance->data >> 12) & 0xFFFFFF00) | ((instance->data >> 8) & 0xFF);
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

    remote_controller(&instance->frame);
    build_waveform(instance);
    instance->tx.front = 0;
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void reset(void *context) {
  subghz_marantec_rx_t *instance = context;
  instance->state.rx.parser_step = MARANTEC_RESET;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_marantec_rx_t *instance = context;
  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;

  switch (instance->state.rx.parser_step) {
    case MARANTEC_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 5) < TIMING.te_delta * 8)) {
        // Found header marantec
        instance->state.rx.parser_step = MARANTEC_DECODER_DATA;
        instance->state.rx.decode_data = 1;
        instance->state.rx.decode_count_bit = 1;
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_RESET,
                                  &instance->manchester_saved_state,
                                  NULL);
      }
      break;
    case MARANTEC_DECODER_DATA:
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
          instance->state.rx.decode_data = 1;
          instance->state.rx.decode_count_bit = 1;
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_RESET,
                                    &instance->manchester_saved_state,
                                    NULL);
        } else {
          instance->state.rx.parser_step = MARANTEC_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = MARANTEC_RESET;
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

static void describe(void *context, subghz_text_t *output) {
  subghz_marantec_rx_t *instance = context;
  remote_controller(&instance->state.frame);

  uint8_t tdata[6] = {instance->state.frame.data >> 48,
                      instance->state.frame.data >> 40,
                      instance->state.frame.data >> 32,
                      instance->state.frame.data >> 24,
                      instance->state.frame.data >> 16,
                      instance->state.frame.data >> 8};

  uint8_t crc = crc8(tdata, sizeof(tdata));
  bool crc_ok = (crc == (instance->state.frame.data & 0xFF));

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%lX%08lX\r\n"
                         "Sn: 0x%07lX \r\n"
                         "CRC: 0x%02X - %s\r\n"
                         "Btn: %X\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF),
                         instance->state.frame.serial,
                         crc,
                         crc_ok ? "Valid" : "Invalid",
                         instance->state.frame.btn);
}

const subghz_codec_ops_t g_subghz_marantec = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_marantec_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 256,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
