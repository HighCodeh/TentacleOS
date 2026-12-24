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
// Upstream 4670a4cbe84a, lib/subghz/protocols/hormann_bisecur.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HORMANN_BISECUR";

#define BISECUR_KEY_BYTES  22U
#define BISECUR_FRAME_BITS (BISECUR_KEY_BYTES * 8U)

static const subghz_timing_t TIMING = {
    .te_short = 208,
    .te_long = 416,
    .te_delta = 104,
    .frame_bits = BISECUR_FRAME_BITS,
};

typedef struct {
  subghz_codec_state_t state;
  uint8_t sync_cnt;
  subghz_manchester_state_t manchester_saved_state;

  uint8_t type;
  uint8_t data[BISECUR_KEY_BYTES];
  uint8_t crc;
} subghz_hormann_bisecur_rx_t;

typedef struct {
  subghz_codec_state_t state;
  uint8_t data[BISECUR_KEY_BYTES];
} subghz_hormann_bisecur_tx_t;

typedef enum {
  HORMANN_BI_SECUR_RESET = 0,
  HORMANN_BI_SECUR_FOUND_PREAMBLE_ALTERNATING_SHORT,
  HORMANN_BI_SECUR_FOUND_PREAMBLE_HIGH_VERY_LONG,
  HORMANN_BI_SECUR_FOUND_PREAMBLE_ALTERNATING_LONG,
  HORMANN_BI_SECUR_FOUND_DATA,
} subghz_hormann_bi_secur_decoder_step_t;

// there is a problem with the function in lib/toolbox/manchester_decoder, so it is reimplemented
// thanks to CodeAllNight (https://github.com/jamisonderek) for sharing his fixed version
static const subghz_manchester_state_t manchester_reset_state = SUBGHZ_MANCHESTER_STATE_MID1;

static void rx_add_bit(subghz_hormann_bisecur_rx_t *instance, bool level);

static void parse_data(subghz_hormann_bisecur_rx_t *instance);

static bool rx_check_crc(subghz_hormann_bisecur_rx_t *instance);

static subghz_pulse_t tx_add_duration_to_upload(subghz_manchester_encoder_result_t result);

static bool manchester_advance_alt(subghz_manchester_state_t state,
                                   subghz_manchester_event_t event,
                                   subghz_manchester_state_t *next_state,
                                   bool *data) {
  bool result = false;
  subghz_manchester_state_t new_state = manchester_reset_state;

  if (event == SUBGHZ_MANCHESTER_EVENT_RESET) {
    new_state = manchester_reset_state;
  } else if (state == SUBGHZ_MANCHESTER_STATE_START1) {
    if (event == SUBGHZ_MANCHESTER_EVENT_SHORT_LOW) {
      new_state = SUBGHZ_MANCHESTER_STATE_MID1;
      result = true;
      if (data)
        *data = false;
    } else if (event == SUBGHZ_MANCHESTER_EVENT_LONG_LOW) {
      new_state = SUBGHZ_MANCHESTER_STATE_START0;
      result = true;
      if (data)
        *data = false;
    } else {
      new_state = manchester_reset_state;
    }
  } else if (state == SUBGHZ_MANCHESTER_STATE_MID1) {
    if (event == SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH) {
      new_state = SUBGHZ_MANCHESTER_STATE_START1;
    } else if (event == SUBGHZ_MANCHESTER_EVENT_SHORT_LOW) {
      new_state = SUBGHZ_MANCHESTER_STATE_START0;
    } else {
      new_state = manchester_reset_state;
    }
  } else if (state == SUBGHZ_MANCHESTER_STATE_START0) {
    if (event == SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH) {
      new_state = SUBGHZ_MANCHESTER_STATE_MID0;
      result = true;
      if (data)
        *data = true;
    } else if (event == SUBGHZ_MANCHESTER_EVENT_LONG_HIGH) {
      new_state = SUBGHZ_MANCHESTER_STATE_START1;
      result = true;
      if (data)
        *data = true;
    } else {
      new_state = manchester_reset_state;
    }
  } else if (state == SUBGHZ_MANCHESTER_STATE_MID0) {
    if (event == SUBGHZ_MANCHESTER_EVENT_SHORT_LOW) {
      new_state = SUBGHZ_MANCHESTER_STATE_START0;
    } else if (event == SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH) {
      new_state = SUBGHZ_MANCHESTER_STATE_START1;
    } else {
      new_state = manchester_reset_state;
    }
  }

  *next_state = new_state;
  return result;
}

static bool build_waveform(subghz_hormann_bisecur_tx_t *instance) {
  size_t index = 0;
  subghz_manchester_encoder_state_t enc_state;
  subghz_manchester_encoder_reset(&enc_state);
  subghz_manchester_encoder_result_t result;

  uint32_t duration_short = (uint32_t)TIMING.te_short;
  uint32_t duration_long = (uint32_t)TIMING.te_long;
  uint32_t duration_half_short = duration_short / 2;

  // Send preamble
  for (uint8_t i = 0; i < 21; i++) {
    uint32_t duration_low = duration_short;
    uint32_t duration_high = duration_short;

    if (i == 0) {
      duration_low += duration_half_short;
    }

    if (i == 20) {
      duration_high = duration_long * 4;
    }

    instance->state.tx.upload[index++] = subghz_pulse_make(false, duration_low);
    instance->state.tx.upload[index++] = subghz_pulse_make(true, duration_high);
  }

  for (uint8_t i = 0; i < 2; i++) {
    instance->state.tx.upload[index++] = subghz_pulse_make(false, duration_long);
    instance->state.tx.upload[index++] = subghz_pulse_make(true, duration_long);
  }

  uint8_t max_byte_index = instance->state.frame.data_count_bit / 8 - 1;

  for (uint8_t i = instance->state.frame.data_count_bit; i > 0; i--) {
    uint8_t bit_index = i - 1;
    uint8_t byte_index = max_byte_index - bit_index / 8;
    bool bit_is_set = !SUBGHZ_BIT(instance->data[byte_index], bit_index & 0x07);

    if (!subghz_manchester_encoder_advance(&enc_state, bit_is_set, &result)) {
      instance->state.tx.upload[index++] = tx_add_duration_to_upload(result);
      subghz_manchester_encoder_advance(&enc_state, bit_is_set, &result);
    }

    instance->state.tx.upload[index++] = tx_add_duration_to_upload(result);
  }

  subghz_pulse_t last_level_duration =
      tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));

  last_level_duration.duration += duration_short + duration_half_short;
  instance->state.tx.upload[index++] = last_level_duration;

  instance->state.tx.size_upload = index;

  return true;
}

static esp_err_t read_frame(subghz_frame_t *frame, subghz_fields_t *fields, uint8_t *key) {
  // Long keys historically require the exact file header, including its line ending.
  if (strstr(fields->text, "Protocol: Hormann BiSecur\n") == NULL &&
      strstr(fields->text, "Protocol: Hormann BiSecur\r\n") == NULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = subghz_frame_read_key(frame, fields, key, BISECUR_KEY_BYTES);
  return error == ESP_OK && frame->data_count_bit == TIMING.frame_bits ? ESP_OK
                                                                       : ESP_ERR_INVALID_ARG;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_hormann_bisecur_tx_t *instance = context;
  esp_err_t error = read_frame(&instance->state.frame, fields, instance->data);
  if (error != ESP_OK)
    return error;
  subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);
  instance->state.tx.is_running = build_waveform(instance);
  return instance->state.tx.is_running ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static void reset(void *context) {
  subghz_hormann_bisecur_rx_t *instance = context;
  instance->state.rx.parser_step = HORMANN_BI_SECUR_RESET;
  memset(instance->data, 0, sizeof(instance->data));
  instance->state.frame.data_count_bit = 0;
  instance->manchester_saved_state = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_hormann_bisecur_rx_t *instance = context;

  uint32_t duration_short = (uint32_t)TIMING.te_short;
  uint32_t duration_long = (uint32_t)TIMING.te_long;
  uint32_t duration_delta = (uint32_t)TIMING.te_delta;
  uint32_t duration_half_short = duration_short / 2;

  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;

  switch (instance->state.rx.parser_step) {
    case HORMANN_BI_SECUR_RESET:
      if (!level &&
          DURATION_DIFF(duration, duration_short + duration_half_short) < duration_delta) {
        instance->state.rx.parser_step = HORMANN_BI_SECUR_FOUND_PREAMBLE_ALTERNATING_SHORT;
      }
      break;
    case HORMANN_BI_SECUR_FOUND_PREAMBLE_ALTERNATING_SHORT:
      if (DURATION_DIFF(duration, duration_short) < duration_delta) {
        // stay on the same step, the pattern repeats around 21 times
        break;
      }

      if (level && DURATION_DIFF(duration, duration_long * 4) < duration_delta) {
        instance->state.rx.parser_step = HORMANN_BI_SECUR_FOUND_PREAMBLE_HIGH_VERY_LONG;
        break;
      }

      instance->state.rx.parser_step = HORMANN_BI_SECUR_RESET;
      break;
    case HORMANN_BI_SECUR_FOUND_PREAMBLE_HIGH_VERY_LONG:
      if (!level && DURATION_DIFF(duration, duration_long) < duration_delta) {
        instance->sync_cnt = 3;
        instance->state.rx.parser_step = HORMANN_BI_SECUR_FOUND_PREAMBLE_ALTERNATING_LONG;
        break;
      }

      instance->state.rx.parser_step = HORMANN_BI_SECUR_RESET;
      break;
    case HORMANN_BI_SECUR_FOUND_PREAMBLE_ALTERNATING_LONG:
      if (level == (instance->sync_cnt-- & 1) &&
          DURATION_DIFF(duration, duration_long) < duration_delta) {
        if (!instance->sync_cnt) {
          manchester_advance_alt(
              instance->manchester_saved_state, event, &instance->manchester_saved_state, NULL);
          instance->state.rx.parser_step = HORMANN_BI_SECUR_FOUND_DATA;
        }

        // stay on the same step, or advance to the next if enough transitions are found
        break;
      }

      instance->state.rx.parser_step = HORMANN_BI_SECUR_RESET;
      break;
    case HORMANN_BI_SECUR_FOUND_DATA:
      if (DURATION_DIFF(duration, duration_short) < duration_delta ||
          (
              // the last bit can be arbitrary long, but it is parsed as a short
              instance->state.frame.data_count_bit == TIMING.frame_bits - 1 &&
              duration > duration_short)) {
        event = !level ? SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH : SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
      }

      if (DURATION_DIFF(duration, duration_long) < duration_delta) {
        event = !level ? SUBGHZ_MANCHESTER_EVENT_LONG_HIGH : SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
      }

      if (event == SUBGHZ_MANCHESTER_EVENT_RESET) {
        reset(instance);
      } else {
        bool new_level;

        if (manchester_advance_alt(instance->manchester_saved_state,
                                   event,
                                   &instance->manchester_saved_state,
                                   &new_level)) {
          rx_add_bit(instance, new_level);
        }
      }
      break;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_hormann_bisecur_rx_t *instance = context;
  return subghz_frame_write_key(
      &instance->state.frame, fields, instance->data, sizeof(instance->data));
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_hormann_bisecur_rx_t *instance = context;
  esp_err_t error = read_frame(&instance->state.frame, fields, instance->data);
  if (error != ESP_OK)
    return error;
  parse_data(instance);
  return ESP_OK;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_hormann_bisecur_rx_t *instance = context;
  bool valid_crc = rx_check_crc(instance);

  subghz_text_cat_printf(output,
                         "%s\r\n"
                         "%dbit CRC:0x%02X %s\r\n"
                         "Type:0x%02X Sn:0x%08lX\r\n"
                         "Key:%016llX\r\n"
                         "Key:%016llX\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         instance->crc,
                         valid_crc ? "OK" : "WRONG",
                         instance->type,
                         instance->state.frame.serial,
                         instance->state.frame.data,
                         instance->state.frame.data_2);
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

static uint8_t rx_crc(subghz_hormann_bisecur_rx_t *instance) {
  switch (instance->type) {
    case 0x50:
      return ~(subghz_bits_crc8(instance->data + 1, 20, 0x07, 0x00) ^ 0x55);
    case 0x70:
      return subghz_bits_crc8le(instance->data, 21, 0x07, 0xFF);
  }

  return 0;
}

static bool rx_check_crc(subghz_hormann_bisecur_rx_t *instance) {
  if (instance->type != 0x50 && instance->type != 0x70) {
    return false;
  }

  return rx_crc(instance) == instance->crc;
}

static void parse_data(subghz_hormann_bisecur_rx_t *instance) {
  instance->type = instance->data[0];

  instance->state.frame.serial = 0;

  for (uint8_t i = 1; i < 5; i++) {
    instance->state.frame.serial = instance->state.frame.serial << 8 | instance->data[i];
  }

  instance->state.frame.data = 0;

  for (uint8_t i = 5; i < 13; i++) {
    instance->state.frame.data = instance->state.frame.data << 8 | instance->data[i];
  }

  instance->state.frame.data_2 = 0;

  for (uint8_t i = 13; i < 21; i++) {
    instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | instance->data[i];
  }

  instance->crc = instance->data[21];
}

static void rx_add_bit(subghz_hormann_bisecur_rx_t *instance, bool level) {
  if (instance->state.frame.data_count_bit >= TIMING.frame_bits) {
    return;
  }

  if (level) {
    uint8_t byte_index = instance->state.frame.data_count_bit / 8;
    uint8_t bit_index = instance->state.frame.data_count_bit % 8;

    instance->data[byte_index] |= 1 << (7 - bit_index);
  }

  instance->state.frame.data_count_bit++;

  if (instance->state.frame.data_count_bit >= TIMING.frame_bits) {
    subghz_codec_emit(&instance->state);
  }
}

const subghz_codec_ops_t g_subghz_hormann_bisecur = {
    .decoder_size = sizeof(subghz_hormann_bisecur_rx_t),
    .encoder_size = sizeof(subghz_hormann_bisecur_tx_t),
    .capacity = 21 * 2 + 2 * 2 + BISECUR_FRAME_BITS * 2 + 1,
    .repeat = 1,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
