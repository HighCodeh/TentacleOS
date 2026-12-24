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
// Upstream 4670a4cbe84a, lib/subghz/protocols/power_smart.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_POWER_SMART";

#define POWER_SMART_PACKET_HEADER      0xFD000000AA000000
#define POWER_SMART_PACKET_HEADER_MASK 0xFF000000FF000000

#define CHANNEL_PATTERN "%c%c%c%c%c%c"
#define CNT_TO_CHANNEL(dip)                                                           \
  (dip & 0x0001 ? '*' : '-'), (dip & 0x0002 ? '*' : '-'), (dip & 0x0004 ? '*' : '-'), \
      (dip & 0x0008 ? '*' : '-'), (dip & 0x0010 ? '*' : '-'), (dip & 0x0020 ? '*' : '-')

static const subghz_timing_t TIMING = {
    .te_short = 225,
    .te_long = 450,
    .te_delta = 100,
    .frame_bits = 64,
};

typedef struct {
  subghz_codec_state_t state;
  subghz_manchester_state_t manchester_saved_state;
  uint16_t header_count;
} subghz_power_smart_rx_t;

typedef enum {
  POWER_SMART_RESET = 0,
  POWER_SMART_DECODER_FOUND_HEADER,
  POWER_SMART_DECODER_DATA,
} subghz_power_smart_decoder_step_t;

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

  for (int i = 8; i > 0; i--) {
    for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
      if (!subghz_manchester_encoder_advance(
              &enc_state, !SUBGHZ_BIT(instance->frame.data, i - 1), &result)) {
        instance->tx.upload[index++] = tx_add_duration_to_upload(result);
        subghz_manchester_encoder_advance(
            &enc_state, !SUBGHZ_BIT(instance->frame.data, i - 1), &result);
      }
      instance->tx.upload[index++] = tx_add_duration_to_upload(result);
    }
  }
  instance->tx.upload[index] =
      tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));
  if (subghz_pulse_high(instance->tx.upload[index])) {
    index++;
  }
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 1111);
  instance->tx.size_upload = index;
}

static void remote_controller(subghz_frame_t *instance) {
  /*
   * Protocol: Manchester encoding, symbol rate ~2222.
   * Packet Format:
   *       0xFDXXXXYYAAZZZZWW where 0xFD and 0xAA sync word
   *                           XXXX = ~ZZZZ, YY=(~WW)-1
   * Example:
   *                               SYNC1 K1 CHANNEL DATA1   K2 DATA2    SYNC2  ~K1 ~CHANNEL ~DATA2
   * ~K2 (~DATA2)-1 0xFD2137ACAADEC852 => 11111101 0 010000 10011011 1 10101100 10101010  1  1011110
   * 1100100  0  01010010 0xFDA137ACAA5EC852 => 11111101 1 010000 10011011 1 10101100 10101010  0
   * 1011110 1100100  0  01010010 0xFDA136ACAA5EC952 => 11111101 1 010000 10011011 0 10101100
   * 10101010  0  1011110 1100100  1  01010010
   *
   * Key:
   *       K1K2
   *        0 0 - key_unknown
   *        0 1 - key_down
   *        1 0 - key_up
   *        1 1 - key_stop
   *
   */

  instance->btn = ((instance->data >> 54) & 0x02) | ((instance->data >> 40) & 0x1);
  instance->serial = ((instance->data >> 33) & 0x3FFF00) | ((instance->data >> 32) & 0xFF);
  instance->cnt = ((instance->data >> 49) & 0x3F);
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
    instance->tx.front = 0; // reset before start
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void reset(void *context) {
  subghz_power_smart_rx_t *instance = context;
  subghz_manchester_advance(instance->manchester_saved_state,
                            SUBGHZ_MANCHESTER_EVENT_RESET,
                            &instance->manchester_saved_state,
                            NULL);
}

static bool check_valid(uint64_t packet) {
  uint32_t data_1 = (uint32_t)((packet >> 40) & 0xFFFF);
  uint32_t data_2 = (uint32_t)((~packet >> 8) & 0xFFFF);
  uint8_t data_3 = (uint8_t)(packet >> 32) & 0xFF;
  uint8_t data_4 = (uint8_t)(((~packet) & 0xFF) - 1);
  return (data_1 == data_2) && (data_3 == data_4);
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_power_smart_rx_t *instance = context;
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
      instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | !data;
    }
    if ((instance->state.rx.decode_data & POWER_SMART_PACKET_HEADER_MASK) ==
        POWER_SMART_PACKET_HEADER) {
      if (check_valid(instance->state.rx.decode_data)) {
        instance->state.frame.data = instance->state.rx.decode_data;
        instance->state.frame.data_count_bit = TIMING.frame_bits;
        subghz_codec_emit(&instance->state);
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
      }
    }
  } else {
    instance->state.rx.decode_data = 0;
    instance->state.rx.decode_count_bit = 0;
    subghz_manchester_advance(instance->manchester_saved_state,
                              SUBGHZ_MANCHESTER_EVENT_RESET,
                              &instance->manchester_saved_state,
                              NULL);
  }
}

static const char *get_name_button(uint8_t btn) {
  btn &= 0x3;
  const char *name_btn[0x4] = {"Unknown", "Down", "Up", "Stop"};
  return name_btn[btn];
}

static void describe(void *context, subghz_text_t *output) {
  subghz_power_smart_rx_t *instance = context;
  remote_controller(&instance->state.frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Sn:0x%07lX \r\n"
                         "Btn:%s\r\n"
                         "Channel:" CHANNEL_PATTERN "\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF),
                         instance->state.frame.serial,
                         get_name_button(instance->state.frame.btn),
                         CNT_TO_CHANNEL(instance->state.frame.cnt));
}

const subghz_codec_ops_t g_subghz_power_smart = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_power_smart_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 1040,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
