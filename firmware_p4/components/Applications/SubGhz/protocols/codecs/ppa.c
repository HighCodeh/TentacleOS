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

// PPA rolling-code mathematics and waveform adapted from @xMasterX and
// Unleashed contributors (GPLv3), unlshd-098, lib/subghz/protocols/ppa.c.
// Modified for TentacleOS on 2026-12-24. See docs/SubGhz/codecs.md#credits.

#include "../subghz_codec.h"

#define PPA_BITS              56U
#define PPA_SECTION_BITS      28U
#define PPA_WORD_MASK         UINT32_C(0x0FFFFFFF)
#define PPA_SERIAL_MASK       UINT32_C(0x003FFFFF)
#define PPA_PAYLOAD_MASK      UINT32_C(0x00FFFFFF)
#define PPA_BTN_MASK          0x3U
#define PPA_ANTI_SLOW         0x5U
#define PPA_ANTI_FAST         0x8U
#define PPA_BASIS_BITS        12U
#define PPA_CNT_MASK          UINT32_C(0xFFF)
#define PPA_FACTORY_ORIGIN    UINT32_C(0x173279)
#define PPA_TE_SLOW           500U
#define PPA_TE_FAST           250U
#define PPA_GAP_SLOW          12260U
#define PPA_GAP_FAST          6280U
#define PPA_GAP_FAST_MIN      4500U
#define PPA_GAP_SLOW_MIN      8500U
#define PPA_GAP_RESET         40000U
#define PPA_SLOW_REPEATS      4U
#define PPA_FAST_REPEATS      3U
#define PPA_UPLOAD_PER_FRAME  (2U + PPA_SECTION_BITS * 2U)
#define PPA_UPLOAD_CAPACITY   ((PPA_SLOW_REPEATS + PPA_FAST_REPEATS) * PPA_UPLOAD_PER_FRAME)
#define PPA_MIN_PERIOD_ERROR  220U
#define PPA_FAST_PERIOD_ERROR 130U
#define PPA_PILOT_SLOW_MIN    350U
#define PPA_PILOT_SLOW_MAX    700U
#define PPA_PILOT_FAST_MIN    150U
#define PPA_PILOT_FAST_MAX    350U

static const char *TAG __attribute__((unused)) = "SUBGHZ_PPA";

static const uint32_t PPA_BASIS[PPA_BASIS_BITS] = {
    UINT32_C(0xCCA3E6),
    UINT32_C(0xA7E18C),
    UINT32_C(0x8258B9),
    UINT32_C(0xC1ACDC),
    UINT32_C(0xB17E11),
    UINT32_C(0x0997F7),
    UINT32_C(0x4D6305),
    UINT32_C(0x7F81FC),
    UINT32_C(0xFE7001),
    UINT32_C(0x2E10FF),
    UINT32_C(0x9788FF),
    UINT32_C(0x1A6C00),
};

static const uint16_t PPA_INVERSE[PPA_BASIS_BITS] = {
    0x025C,
    0x012E,
    0x01EE,
    0x018E,
    0x03E2,
    0x02D4,
    0x016A,
    0x01CC,
    0x0139,
    0x0FB0,
    0x0F3A,
    0x04B8,
};

typedef enum {
  PPA_RESET = 0,
  PPA_PILOT,
  PPA_SAVE_LOW,
  PPA_CHECK_HIGH,
} subghz_ppa_step_t;

typedef struct {
  subghz_codec_state_t base;
  uint32_t last_slow;
  uint32_t last_gap;
  uint32_t sync_serial;
  uint32_t sync_payload;
  uint16_t sync_count;
  uint16_t sync_mask;
  uint16_t te_last;
  uint8_t slow_repeats;
  uint8_t bit_count;
  subghz_ppa_step_t step;
  bool has_sync;
  bool is_fast;
  bool fast_emitted;
} subghz_ppa_rx_t;

typedef struct {
  subghz_codec_state_t base;
} subghz_ppa_tx_t;

static uint32_t ppa_linear_mask(uint16_t count) {
  uint32_t result = 0;
  for (uint8_t index = 0; index < PPA_BASIS_BITS; ++index) {
    if ((count >> index) & 1U)
      result ^= PPA_BASIS[index];
  }
  return result;
}

static uint16_t ppa_solve_counter(uint32_t difference) {
  uint16_t result = 0;
  uint16_t low = (uint16_t)difference;
  for (uint8_t index = 0; index < PPA_BASIS_BITS; ++index) {
    if (__builtin_parity((unsigned)(low & PPA_INVERSE[index])))
      result |= (uint16_t)(1U << index);
  }
  return result;
}

static void ppa_store_key(uint8_t *key, uint64_t value) {
  for (size_t index = 0; index < sizeof(uint64_t); ++index)
    key[sizeof(uint64_t) - index - 1U] = (uint8_t)(value >> (index * 8U));
}

static void ppa_emit(subghz_ppa_rx_t *rx, uint64_t data) {
  uint32_t slow = (uint32_t)(data >> PPA_SECTION_BITS) & PPA_WORD_MASK;
  uint32_t fast = (uint32_t)data & PPA_WORD_MASK;
  uint32_t serial = (slow >> 6) & PPA_SERIAL_MASK;
  uint8_t button = (uint8_t)((slow >> 4) & PPA_BTN_MASK);
  uint32_t payload = (fast >> 4) & PPA_PAYLOAD_MASK;
  uint16_t default_count = ppa_solve_counter(payload ^ PPA_FACTORY_ORIGIN);

  if (!rx->has_sync || rx->sync_serial != serial) {
    rx->has_sync = true;
    rx->sync_serial = serial;
    rx->sync_payload = payload;
    rx->sync_count = default_count;
    rx->sync_mask = 0;
  } else if (payload != rx->sync_payload) {
    uint32_t step_difference = rx->sync_payload ^ payload;
    uint16_t flips = ppa_solve_counter(step_difference);
    if (flips != 0 && (((flips + 1U) & flips) == 0U) && ppa_linear_mask(flips) == step_difference) {
      uint16_t low_bits = (uint16_t)((flips + 1U) >> 1U);
      rx->sync_mask |= flips;
      rx->sync_count = (uint16_t)((default_count & ~rx->sync_mask) |
                                  (((rx->sync_count + 1U) & rx->sync_mask & ~flips) | low_bits));
    } else {
      rx->sync_count = default_count;
      rx->sync_mask = 0;
    }
    rx->sync_payload = payload;
  }

  rx->base.frame.data = data;
  rx->base.frame.data_count_bit = PPA_BITS;
  rx->base.frame.serial = serial;
  rx->base.frame.btn = button;
  rx->base.frame.cnt = rx->sync_count;
  subghz_codec_emit(&rx->base);
}

static void ppa_reset(void *context) {
  subghz_ppa_rx_t *rx = context;
  rx->step = PPA_RESET;
  rx->last_slow = 0;
  rx->last_gap = 0;
  rx->sync_serial = 0;
  rx->sync_payload = 0;
  rx->sync_count = 0;
  rx->sync_mask = 0;
  rx->te_last = 0;
  rx->slow_repeats = 0;
  rx->bit_count = 0;
  rx->has_sync = false;
  rx->is_fast = false;
  rx->fast_emitted = false;
}

static void ppa_finish_section(subghz_ppa_rx_t *rx, uint32_t duration) {
  if (rx->step == PPA_SAVE_LOW && rx->bit_count == PPA_SECTION_BITS) {
    uint32_t word = (uint32_t)rx->base.rx.bits & PPA_WORD_MASK;
    if (!rx->is_fast) {
      if ((word & 0xFU) == PPA_ANTI_SLOW) {
        if (rx->slow_repeats > 0 && word == rx->last_slow) {
          if (rx->slow_repeats < UINT8_MAX)
            ++rx->slow_repeats;
        } else {
          rx->last_slow = word;
          rx->slow_repeats = 1;
        }
        rx->fast_emitted = false;
      }
    } else if ((word & 0xFU) == PPA_ANTI_FAST && rx->slow_repeats > 0 && !rx->fast_emitted) {
      rx->fast_emitted = true;
      ppa_emit(rx, ((uint64_t)rx->last_slow << PPA_SECTION_BITS) | word);
    }
  }
  if (duration > PPA_GAP_RESET) {
    rx->slow_repeats = 0;
    rx->fast_emitted = false;
  }
  rx->last_gap = duration;
  rx->step = PPA_PILOT;
}

static void ppa_feed(void *context, bool level, uint32_t duration) {
  subghz_ppa_rx_t *rx = context;
  if (!level && duration >= PPA_GAP_FAST_MIN) {
    ppa_finish_section(rx, duration);
    return;
  }

  switch (rx->step) {
    case PPA_RESET:
      break;
    case PPA_PILOT:
      if (level && rx->last_gap >= PPA_GAP_SLOW_MIN && duration >= PPA_PILOT_SLOW_MIN &&
          duration <= PPA_PILOT_SLOW_MAX) {
        rx->is_fast = false;
        rx->base.rx.bits = 0;
        rx->bit_count = 0;
        rx->step = PPA_SAVE_LOW;
      } else if (level && rx->last_gap < PPA_GAP_SLOW_MIN && rx->slow_repeats > 0 &&
                 duration >= PPA_PILOT_FAST_MIN && duration < PPA_PILOT_FAST_MAX) {
        rx->is_fast = true;
        rx->base.rx.bits = 0;
        rx->bit_count = 0;
        rx->step = PPA_SAVE_LOW;
      } else {
        rx->step = PPA_RESET;
      }
      break;
    case PPA_SAVE_LOW:
      if (!level && rx->bit_count < PPA_SECTION_BITS) {
        rx->te_last = (uint16_t)duration;
        rx->step = PPA_CHECK_HIGH;
      } else {
        rx->step = PPA_RESET;
      }
      break;
    case PPA_CHECK_HIGH:
      if (level) {
        uint32_t period = rx->te_last + duration;
        uint32_t unit = rx->is_fast ? PPA_TE_FAST : PPA_TE_SLOW;
        uint32_t error = rx->is_fast ? PPA_FAST_PERIOD_ERROR : PPA_MIN_PERIOD_ERROR;
        if (DURATION_DIFF(period, unit * 3U) >= error) {
          rx->step = PPA_RESET;
        } else if (DURATION_DIFF(rx->te_last, unit) < error &&
                   DURATION_DIFF(duration, unit * 2U) < error) {
          subghz_bits_add_bit(&rx->base.rx, 0);
          ++rx->bit_count;
          rx->step = PPA_SAVE_LOW;
        } else if (DURATION_DIFF(rx->te_last, unit * 2U) < error &&
                   DURATION_DIFF(duration, unit) < error) {
          subghz_bits_add_bit(&rx->base.rx, 1);
          ++rx->bit_count;
          rx->step = PPA_SAVE_LOW;
        } else {
          rx->step = PPA_RESET;
        }
      } else {
        rx->step = PPA_RESET;
      }
      break;
  }
}

static esp_err_t ppa_save(void *context, subghz_fields_t *fields) {
  subghz_ppa_rx_t *rx = context;
  uint8_t key[sizeof(uint64_t)];
  uint32_t serial = rx->base.frame.serial;
  uint32_t button = rx->base.frame.btn;
  uint32_t count = rx->base.frame.cnt & PPA_CNT_MASK;
  ppa_store_key(key, rx->base.frame.data);
  if (subghz_frame_write_key(&rx->base.frame, fields, key, sizeof(key)) != ESP_OK ||
      !subghz_fields_write_uint32(fields, "Serial", &serial, 1) ||
      !subghz_fields_write_uint32(fields, "Btn", &button, 1) ||
      !subghz_fields_write_uint32(fields, "Cnt", &count, 1))
    return ESP_ERR_INVALID_SIZE;
  return ESP_OK;
}

static esp_err_t ppa_load(void *context, subghz_fields_t *fields) {
  subghz_ppa_rx_t *rx = context;
  if (subghz_frame_read_bits(&rx->base.frame, fields, PPA_BITS) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  uint32_t serial = ((uint32_t)(rx->base.frame.data >> PPA_SECTION_BITS) >> 6U) & PPA_SERIAL_MASK;
  uint32_t button = ((uint32_t)(rx->base.frame.data >> PPA_SECTION_BITS) >> 4U) & PPA_BTN_MASK;
  uint32_t count =
      ppa_solve_counter(((uint32_t)rx->base.frame.data & PPA_WORD_MASK) >> 4U ^ PPA_FACTORY_ORIGIN);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Serial", &serial, 1);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Btn", &button, 1);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Cnt", &count, 1);
  rx->base.frame.serial = serial;
  rx->base.frame.btn = (uint8_t)button;
  rx->base.frame.cnt = count & PPA_CNT_MASK;
  return ESP_OK;
}

static esp_err_t ppa_prepare(void *context, subghz_fields_t *fields) {
  subghz_ppa_tx_t *tx = context;
  uint8_t key[sizeof(uint64_t)];
  if (subghz_frame_read_key(&tx->base.frame, fields, key, sizeof(key)) != ESP_OK ||
      tx->base.frame.data_count_bit != PPA_BITS)
    return ESP_ERR_INVALID_ARG;
  tx->base.frame.data = 0;
  for (size_t index = 0; index < sizeof(key); ++index)
    tx->base.frame.data = (tx->base.frame.data << 8U) | key[index];

  uint32_t repeat = 1;
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Repeat", &repeat, 1);
  tx->base.tx.repeat = repeat;
  tx->base.tx.front = 0;
  tx->base.tx.size_upload = PPA_UPLOAD_CAPACITY;
  size_t index = 0;
  uint32_t slow = (uint32_t)(tx->base.frame.data >> PPA_SECTION_BITS) & PPA_WORD_MASK;
  uint32_t fast = (uint32_t)tx->base.frame.data & PPA_WORD_MASK;
  const uint32_t words[] = {slow, slow, slow, slow, fast, fast, fast};
  const uint32_t units[] = {
      PPA_TE_SLOW, PPA_TE_SLOW, PPA_TE_SLOW, PPA_TE_SLOW, PPA_TE_FAST, PPA_TE_FAST, PPA_TE_FAST};
  const uint32_t gaps[] = {PPA_GAP_SLOW,
                           PPA_GAP_SLOW,
                           PPA_GAP_SLOW,
                           PPA_GAP_SLOW,
                           PPA_GAP_FAST,
                           PPA_GAP_FAST,
                           PPA_GAP_FAST};
  for (size_t frame = 0; frame < SUBGHZ_COUNT_OF(words); ++frame) {
    tx->base.tx.upload[index++] = subghz_pulse_make(false, gaps[frame]);
    tx->base.tx.upload[index++] = subghz_pulse_make(true, units[frame]);
    for (uint8_t bit = PPA_SECTION_BITS; bit > 0; --bit) {
      bool value = (words[frame] >> (bit - 1U)) & 1U;
      tx->base.tx.upload[index++] = subghz_pulse_make(false, units[frame] * (value ? 2U : 1U));
      tx->base.tx.upload[index++] = subghz_pulse_make(true, units[frame] * (value ? 1U : 2U));
    }
  }
  tx->base.tx.size_upload = index;
  tx->base.tx.is_running = true;
  return ESP_OK;
}

static void ppa_describe(void *context, subghz_text_t *text) {
  subghz_ppa_rx_t *rx = context;
  subghz_text_printf(text,
                     "%s %ubits\nSerial: 0x%06lX\nBtn: %u\nCnt: 0x%03lX\nRolling: 0x%06lX",
                     rx->base.frame.protocol_name,
                     (unsigned)rx->base.frame.data_count_bit,
                     (unsigned long)rx->base.frame.serial,
                     (unsigned)rx->base.frame.btn,
                     (unsigned long)rx->base.frame.cnt,
                     (unsigned long)(((uint32_t)rx->base.frame.data & PPA_WORD_MASK) >> 4U));
}

static const subghz_timing_t PPA_TIMING = {
    .te_short = PPA_TE_FAST,
    .te_long = PPA_TE_SLOW,
    .te_delta = 130,
    .frame_bits = PPA_BITS,
};

const subghz_codec_ops_t g_subghz_ppa = {
    .timing = &PPA_TIMING,
    .decoder_size = sizeof(subghz_ppa_rx_t),
    .reset = ppa_reset,
    .feed = ppa_feed,
    .save = ppa_save,
    .load = ppa_load,
    .describe = ppa_describe,
    .encoder_size = sizeof(subghz_ppa_tx_t),
    .capacity = PPA_UPLOAD_CAPACITY,
    .repeat = 1,
    .prepare = ppa_prepare,
};
