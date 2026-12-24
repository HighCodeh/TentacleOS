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

// HT6P20B framing and payload layout adapted from Unleashed contributors
// (GPLv3), unlshd-098, lib/subghz/protocols/holtek_ht6p20b.c.
// Modified for TentacleOS on 2026-12-24. See docs/SubGhz/codecs.md#credits.

#include "../subghz_codec.h"

#define HT6P20B_BITS            28U
#define HT6P20B_WORD_MASK       UINT32_C(0x0FFFFFFF)
#define HT6P20B_SERIAL_MASK     UINT32_C(0x003FFFFF)
#define HT6P20B_BTN_MASK        0x3U
#define HT6P20B_ANTI_CODE       0x5U
#define HT6P20B_PILOT_UNITS     23U
#define HT6P20B_PILOT_MIN_UNITS 18U
#define HT6P20B_PILOT_MAX_UNITS 28U
#define HT6P20B_TE_DEFAULT      500U
#define HT6P20B_TE_MIN          270U
#define HT6P20B_TE_MAX          700U
#define HT6P20B_START_MIN       200U
#define HT6P20B_START_MAX       850U
#define HT6P20B_GAP_MIN         4500U
#define HT6P20B_MIN_REPEATS     5U
#define HT6P20B_TX_REPEATS      8U
#define HT6P20B_UPLOAD_CAPACITY (2U + HT6P20B_BITS * 2U)
#define HT6P20B_PERIOD_MIN      (HT6P20B_TE_MIN * 3U)
#define HT6P20B_PERIOD_MAX      (HT6P20B_TE_MAX * 3U)

static const char *TAG __attribute__((unused)) = "SUBGHZ_HOLTEK_HT6P20B";

typedef enum {
  HT6P20B_RESET = 0,
  HT6P20B_FOUND_START,
  HT6P20B_SAVE_LOW,
  HT6P20B_CHECK_HIGH,
} subghz_ht6p20b_step_t;

typedef struct {
  subghz_codec_state_t base;
  uint32_t te;
  uint32_t guard;
  uint32_t last_data;
  uint16_t te_last;
  uint8_t repeat_count;
  uint8_t bit_count;
  subghz_ht6p20b_step_t step;
} subghz_ht6p20b_rx_t;

typedef struct {
  subghz_codec_state_t base;
} subghz_ht6p20b_tx_t;

static void store_key(uint8_t *key, uint32_t data) {
  for (size_t index = 0; index < sizeof(uint64_t); ++index)
    key[sizeof(uint64_t) - index - 1U] = (uint8_t)((uint64_t)data >> (index * 8U));
}

static void holtek_reset(void *context) {
  subghz_ht6p20b_rx_t *rx = context;
  rx->te = 0;
  rx->guard = 0;
  rx->last_data = 0;
  rx->te_last = 0;
  rx->repeat_count = 0;
  rx->bit_count = 0;
  rx->step = HT6P20B_RESET;
}

static void holtek_emit(subghz_ht6p20b_rx_t *rx, uint32_t data, uint32_t te) {
  rx->base.frame.data = data;
  rx->base.frame.data_count_bit = HT6P20B_BITS;
  rx->base.frame.serial = (data >> 6U) & HT6P20B_SERIAL_MASK;
  rx->base.frame.btn = (uint8_t)((data >> 4U) & HT6P20B_BTN_MASK);
  rx->base.te = te;
  subghz_codec_emit(&rx->base);
}

static void holtek_finish_frame(subghz_ht6p20b_rx_t *rx, uint32_t gap) {
  if (rx->step == HT6P20B_SAVE_LOW && rx->bit_count == HT6P20B_BITS) {
    uint32_t data = (uint32_t)rx->base.rx.bits & HT6P20B_WORD_MASK;
    uint32_t te = rx->te / (HT6P20B_BITS * 3U + 1U);
    uint32_t gap_min = te * HT6P20B_PILOT_MIN_UNITS;
    uint32_t gap_max = te * HT6P20B_PILOT_MAX_UNITS;
    bool guard_valid = rx->guard >= gap_min && rx->guard <= gap_max;
    bool gap_valid = gap >= gap_min && gap <= gap_max;
    if (te >= HT6P20B_TE_MIN && te <= HT6P20B_TE_MAX && (data & 0xFU) == HT6P20B_ANTI_CODE &&
        guard_valid && gap_valid && (guard_valid || gap_valid)) {
      if (rx->repeat_count > 0 && data == rx->last_data) {
        if (rx->repeat_count < UINT8_MAX)
          ++rx->repeat_count;
      } else {
        rx->last_data = data;
        rx->repeat_count = 1;
      }
      if (rx->repeat_count >= HT6P20B_MIN_REPEATS)
        holtek_emit(rx, data, te);
      if (gap > gap_max)
        rx->repeat_count = 0;
    } else {
      rx->repeat_count = 0;
    }
  } else {
    rx->repeat_count = 0;
  }
  rx->guard = gap;
  rx->step = HT6P20B_FOUND_START;
}

static void holtek_feed(void *context, bool level, uint32_t duration) {
  subghz_ht6p20b_rx_t *rx = context;
  if (!level && duration >= HT6P20B_GAP_MIN) {
    holtek_finish_frame(rx, duration);
    return;
  }

  switch (rx->step) {
    case HT6P20B_RESET:
      break;
    case HT6P20B_FOUND_START:
      if (level && duration >= HT6P20B_START_MIN && duration <= HT6P20B_START_MAX) {
        rx->base.rx.bits = 0;
        rx->bit_count = 0;
        rx->te = duration;
        rx->step = HT6P20B_SAVE_LOW;
      } else {
        rx->step = HT6P20B_RESET;
        rx->repeat_count = 0;
      }
      break;
    case HT6P20B_SAVE_LOW:
      if (!level && rx->bit_count < HT6P20B_BITS) {
        rx->te_last = (uint16_t)duration;
        rx->step = HT6P20B_CHECK_HIGH;
      } else {
        rx->step = HT6P20B_RESET;
        rx->repeat_count = 0;
      }
      break;
    case HT6P20B_CHECK_HIGH:
      if (level) {
        uint32_t low = rx->te_last;
        uint32_t period = low + duration;
        bool period_valid = period >= HT6P20B_PERIOD_MIN && period <= HT6P20B_PERIOD_MAX;
        if (period_valid && rx->bit_count > 0) {
          uint32_t ticks = rx->bit_count * 3U + 1U;
          uint32_t reference = rx->te * 3U;
          if (DURATION_DIFF(period * ticks, reference) * 4U >= reference)
            period_valid = false;
        }
        if (period_valid && low * 5U >= period && low * 5U <= period * 2U) {
          subghz_bits_add_bit(&rx->base.rx, 0);
          ++rx->bit_count;
          rx->te += period;
          rx->step = HT6P20B_SAVE_LOW;
        } else if (period_valid && low * 5U >= period * 3U && low * 5U <= period * 4U) {
          subghz_bits_add_bit(&rx->base.rx, 1);
          ++rx->bit_count;
          rx->te += period;
          rx->step = HT6P20B_SAVE_LOW;
        } else {
          rx->step = HT6P20B_RESET;
          rx->repeat_count = 0;
        }
      } else {
        rx->step = HT6P20B_RESET;
        rx->repeat_count = 0;
      }
      break;
  }
}

static esp_err_t holtek_save(void *context, subghz_fields_t *fields) {
  subghz_ht6p20b_rx_t *rx = context;
  uint8_t key[sizeof(uint64_t)];
  uint32_t serial = rx->base.frame.serial;
  uint32_t button = rx->base.frame.btn;
  uint32_t te = rx->base.te;
  store_key(key, (uint32_t)rx->base.frame.data);
  if (subghz_frame_write_key(&rx->base.frame, fields, key, sizeof(key)) != ESP_OK ||
      !subghz_fields_write_uint32(fields, "Serial", &serial, 1) ||
      !subghz_fields_write_uint32(fields, "Btn", &button, 1) ||
      !subghz_fields_write_uint32(fields, "TE", &te, 1))
    return ESP_ERR_INVALID_SIZE;
  return ESP_OK;
}

static esp_err_t holtek_load(void *context, subghz_fields_t *fields) {
  subghz_ht6p20b_rx_t *rx = context;
  if (subghz_frame_read_bits(&rx->base.frame, fields, HT6P20B_BITS) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  uint32_t data = (uint32_t)rx->base.frame.data & HT6P20B_WORD_MASK;
  uint32_t serial = (data >> 6U) & HT6P20B_SERIAL_MASK;
  uint32_t button = (data >> 4U) & HT6P20B_BTN_MASK;
  uint32_t te = HT6P20B_TE_DEFAULT;
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Serial", &serial, 1);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Btn", &button, 1);
  subghz_fields_rewind(fields);
  if (subghz_fields_read_uint32(fields, "TE", &te, 1) &&
      (te < HT6P20B_TE_MIN || te > HT6P20B_TE_MAX))
    te = HT6P20B_TE_DEFAULT;
  rx->base.frame.serial = serial;
  rx->base.frame.btn = (uint8_t)button;
  rx->base.te = te;
  return ESP_OK;
}

static esp_err_t holtek_prepare(void *context, subghz_fields_t *fields) {
  subghz_ht6p20b_tx_t *tx = context;
  uint8_t key[sizeof(uint64_t)];
  if (subghz_frame_read_key(&tx->base.frame, fields, key, sizeof(key)) != ESP_OK ||
      tx->base.frame.data_count_bit != HT6P20B_BITS)
    return ESP_ERR_INVALID_ARG;
  tx->base.frame.data = 0;
  for (size_t index = 0; index < sizeof(key); ++index)
    tx->base.frame.data = (tx->base.frame.data << 8U) | key[index];

  uint32_t te = HT6P20B_TE_DEFAULT;
  subghz_fields_rewind(fields);
  if (subghz_fields_read_uint32(fields, "TE", &te, 1) &&
      (te < HT6P20B_TE_MIN || te > HT6P20B_TE_MAX))
    te = HT6P20B_TE_DEFAULT;

  tx->base.tx.repeat = HT6P20B_TX_REPEATS;
  tx->base.tx.front = 0;
  tx->base.tx.size_upload = HT6P20B_UPLOAD_CAPACITY;
  size_t index = 0;
  tx->base.tx.upload[index++] = subghz_pulse_make(false, te * HT6P20B_PILOT_UNITS);
  tx->base.tx.upload[index++] = subghz_pulse_make(true, te);
  for (uint8_t bit = HT6P20B_BITS; bit > 0; --bit) {
    bool value = ((uint32_t)tx->base.frame.data >> (bit - 1U)) & 1U;
    tx->base.tx.upload[index++] = subghz_pulse_make(false, te * (value ? 2U : 1U));
    tx->base.tx.upload[index++] = subghz_pulse_make(true, te * (value ? 1U : 2U));
  }
  tx->base.tx.size_upload = index;
  tx->base.tx.is_running = true;
  return ESP_OK;
}

static void holtek_describe(void *context, subghz_text_t *text) {
  subghz_ht6p20b_rx_t *rx = context;
  subghz_text_printf(text,
                     "%s %ubits\nSerial: 0x%06lX\nBtn: %u\nTE: %luus",
                     rx->base.frame.protocol_name,
                     (unsigned)rx->base.frame.data_count_bit,
                     (unsigned long)rx->base.frame.serial,
                     (unsigned)rx->base.frame.btn,
                     (unsigned long)rx->base.te);
}

static const subghz_timing_t HT6P20B_TIMING = {
    .te_short = HT6P20B_TE_DEFAULT,
    .te_long = HT6P20B_TE_DEFAULT * 2U,
    .te_delta = 120,
    .frame_bits = HT6P20B_BITS,
};

const subghz_codec_ops_t g_subghz_holtek_ht6p20b = {
    .timing = &HT6P20B_TIMING,
    .decoder_size = sizeof(subghz_ht6p20b_rx_t),
    .reset = holtek_reset,
    .feed = holtek_feed,
    .save = holtek_save,
    .load = holtek_load,
    .describe = holtek_describe,
    .encoder_size = sizeof(subghz_ht6p20b_tx_t),
    .capacity = HT6P20B_UPLOAD_CAPACITY,
    .repeat = HT6P20B_TX_REPEATS,
    .prepare = holtek_prepare,
};
