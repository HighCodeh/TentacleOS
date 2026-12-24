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

// Star Line, KIA Seed and Scher-Khan framing adapted from Momentum and
// Flipper Zero contributors (GPLv3), mntm-012, lib/subghz/protocols.
// Modified for TentacleOS on 2026-12-24. See docs/SubGhz/codecs.md#credits.

#include "../subghz_codec.h"
#include "subghz_keeloq.h"

#define PAIR_MAX_BITS        82U
#define PAIR_KEY_BYTES       ((PAIR_MAX_BITS + 7U) / 8U)
#define PAIR_UPLOAD_CAPACITY 256U
#define PAIR_GUARD_US        2000U

#define STAR_BITS         64U
#define STAR_HEADER_PAIRS 6U
#define STAR_HEADER_US    1000U
#define STAR_SHORT_US     250U
#define STAR_LONG_US      500U
#define STAR_TOLERANCE_US 120U
#define STAR_STOP_US      620U

#define KIA_BITS         61U
#define KIA_HEADER_PAIRS 18U
#define KIA_SHORT_US     250U
#define KIA_LONG_US      500U
#define KIA_TOLERANCE_US 100U
#define KIA_STOP_US      700U

#define SCHER_HEADER_PAIRS 3U
#define SCHER_HEADER_US    1500U
#define SCHER_START_US     750U
#define SCHER_SHORT_US     750U
#define SCHER_LONG_US      1100U
#define SCHER_TOLERANCE_US 150U
#define SCHER_STOP_US      1400U
#define SCHER_MIN_BITS     35U
#define SCHER_MAX_BITS     82U

static const char *TAG __attribute__((unused)) = "SUBGHZ_PAIRED_FRAMES";

typedef enum {
  PAIR_STAR_LINE = 0,
  PAIR_KIA,
  PAIR_SCHER_KHAN,
} subghz_pair_kind_t;

typedef enum {
  PAIR_IDLE = 0,
  PAIR_HEADER_SPACE,
  PAIR_HEADER_MARK,
  PAIR_DATA_MARK,
  PAIR_DATA_SPACE,
} subghz_pair_step_t;

typedef struct {
  subghz_pair_kind_t kind;
  uint16_t header_mark_us;
  uint16_t header_tolerance_us;
  uint8_t header_pairs;
  uint16_t start_us;
  uint16_t short_us;
  uint16_t long_us;
  uint16_t tolerance_us;
  uint16_t stop_us;
  uint16_t min_bits;
  uint16_t max_bits;
  bool has_start;
  bool start_is_bit;
} subghz_pair_profile_t;

typedef struct {
  subghz_codec_state_t base;
  uint8_t bits[PAIR_MAX_BITS];
  uint32_t mark_us;
  uint16_t bit_count;
  uint8_t header_count;
  subghz_pair_step_t step;
  subghz_pair_kind_t kind;
  bool start_seen;
} subghz_pair_rx_t;

typedef struct {
  subghz_codec_state_t base;
  uint8_t bits[PAIR_MAX_BITS];
  uint16_t bit_count;
  subghz_pair_kind_t kind;
} subghz_pair_tx_t;

static const subghz_pair_profile_t STAR_PROFILE = {
    .kind = PAIR_STAR_LINE,
    .header_mark_us = STAR_HEADER_US,
    .header_tolerance_us = STAR_TOLERANCE_US * 2U,
    .header_pairs = STAR_HEADER_PAIRS,
    .short_us = STAR_SHORT_US,
    .long_us = STAR_LONG_US,
    .tolerance_us = STAR_TOLERANCE_US,
    .stop_us = STAR_STOP_US,
    .min_bits = STAR_BITS,
    .max_bits = STAR_BITS + 2U,
};

static const subghz_pair_profile_t KIA_PROFILE = {
    .kind = PAIR_KIA,
    .header_mark_us = KIA_SHORT_US,
    .header_tolerance_us = KIA_TOLERANCE_US,
    .header_pairs = KIA_HEADER_PAIRS,
    .start_us = KIA_LONG_US,
    .short_us = KIA_SHORT_US,
    .long_us = KIA_LONG_US,
    .tolerance_us = KIA_TOLERANCE_US,
    .stop_us = KIA_STOP_US,
    .min_bits = KIA_BITS,
    .max_bits = KIA_BITS,
    .has_start = true,
    .start_is_bit = true,
};

static const subghz_pair_profile_t SCHER_PROFILE = {
    .kind = PAIR_SCHER_KHAN,
    .header_mark_us = SCHER_HEADER_US,
    .header_tolerance_us = SCHER_TOLERANCE_US,
    .header_pairs = SCHER_HEADER_PAIRS,
    .start_us = SCHER_START_US,
    .short_us = SCHER_SHORT_US,
    .long_us = SCHER_LONG_US,
    .tolerance_us = SCHER_TOLERANCE_US,
    .stop_us = SCHER_STOP_US,
    .min_bits = SCHER_MIN_BITS,
    .max_bits = SCHER_MAX_BITS,
    .has_start = true,
    .start_is_bit = false,
};

static void pair_init_rx(void *context, subghz_keys_t *keys) {
  (void)context;
  (void)keys;
  if (subghz_keeloq_mfkey_count() == 0)
    subghz_keeloq_load_mfkeys();
}

static bool near_duration(uint32_t value, uint32_t expected, uint32_t tolerance) {
  return DURATION_DIFF(value, expected) < tolerance;
}

static void pair_reset(void *context) {
  subghz_pair_rx_t *rx = context;
  rx->mark_us = 0;
  rx->bit_count = 0;
  rx->header_count = 0;
  rx->step = PAIR_IDLE;
  rx->start_seen = false;
  memset(rx->bits, 0, sizeof(rx->bits));
}

static void pair_append_bit(subghz_pair_rx_t *rx, bool bit) {
  if (rx->bit_count < PAIR_MAX_BITS)
    rx->bits[rx->bit_count++] = bit ? 1U : 0U;
}

static uint64_t pair_bits_to_u64(const uint8_t *bits, uint16_t bit_count) {
  uint64_t value = 0;
  uint16_t start = bit_count > 64U ? (uint16_t)(bit_count - 64U) : 0U;
  for (uint16_t index = start; index < bit_count; ++index)
    value = (value << 1U) | bits[index];
  return value;
}

static void
pair_bits_to_bytes(const uint8_t *bits, uint16_t bit_count, uint8_t *bytes, size_t byte_count) {
  size_t padding = byte_count * 8U - bit_count;
  memset(bytes, 0, byte_count);
  for (uint16_t index = 0; index < bit_count; ++index)
    if (bits[index])
      bytes[(padding + index) / 8U] |= (uint8_t)(1U << (7U - ((padding + index) % 8U)));
}

static bool
pair_bytes_to_bits(const uint8_t *bytes, size_t byte_count, uint16_t bit_count, uint8_t *bits) {
  if (bit_count == 0 || bit_count > PAIR_MAX_BITS || byte_count != (bit_count + 7U) / 8U)
    return false;
  size_t padding = byte_count * 8U - bit_count;
  for (uint16_t index = 0; index < bit_count; ++index)
    bits[index] =
        (uint8_t)((bytes[(padding + index) / 8U] >> (7U - ((padding + index) % 8U))) & 1U);
  return true;
}

static void pair_decode_fields(subghz_pair_rx_t *rx) {
  uint64_t data = pair_bits_to_u64(rx->bits, rx->bit_count);
  rx->base.frame.data = data;
  rx->base.frame.data_count_bit = rx->bit_count;
  rx->base.frame.serial = 0;
  rx->base.frame.btn = 0;
  rx->base.frame.cnt = 0;

  if (rx->kind == PAIR_STAR_LINE && rx->bit_count == STAR_BITS) {
    uint64_t reversed = subghz_keeloq_reverse64(data);
    uint32_t fix = (uint32_t)(reversed >> 32U);
    uint32_t hop = (uint32_t)reversed;
    keeloq_result_t result = {0};
    rx->base.frame.serial = fix & UINT32_C(0x00FFFFFF);
    rx->base.frame.btn = (uint8_t)(fix >> 24U);
    if (subghz_keeloq_decode_key(data, &result))
      rx->base.frame.cnt = result.counter;
    (void)hop;
  } else if (rx->kind == PAIR_KIA && rx->bit_count == KIA_BITS) {
    rx->base.frame.serial = (uint32_t)((data >> 12U) & UINT64_C(0x0FFFFFFF));
    rx->base.frame.btn = (uint8_t)((data >> 8U) & 0xFU);
    rx->base.frame.cnt = (uint32_t)((data >> 40U) & UINT64_C(0xFFFF));
  } else if (rx->kind == PAIR_SCHER_KHAN && rx->bit_count == 51U) {
    rx->base.frame.serial =
        (uint32_t)(((data >> 24U) & UINT64_C(0xFFFFFF0)) | ((data >> 20U) & UINT64_C(0xF)));
    rx->base.frame.btn = (uint8_t)((data >> 24U) & 0xFU);
    rx->base.frame.cnt = (uint32_t)(data & UINT64_C(0xFFFF));
  }
}

static void pair_emit(subghz_pair_rx_t *rx, const subghz_pair_profile_t *profile) {
  if (rx->bit_count < profile->min_bits || rx->bit_count > profile->max_bits)
    return;
  pair_decode_fields(rx);
  subghz_codec_emit(&rx->base);
  rx->step = PAIR_IDLE;
  rx->header_count = 0;
  rx->start_seen = false;
}

static void pair_start_data(subghz_pair_rx_t *rx, const subghz_pair_profile_t *profile) {
  rx->bit_count = 0;
  memset(rx->bits, 0, sizeof(rx->bits));
  rx->start_seen = !profile->has_start;
  rx->step = PAIR_DATA_MARK;
}

static void pair_feed_with_profile(subghz_pair_rx_t *rx,
                                   const subghz_pair_profile_t *profile,
                                   bool level,
                                   uint32_t duration) {
  rx->kind = profile->kind;
  switch (rx->step) {
    case PAIR_IDLE:
      if (level && near_duration(duration, profile->header_mark_us, profile->header_tolerance_us)) {
        rx->header_count = 1;
        rx->step = PAIR_HEADER_SPACE;
      }
      break;
    case PAIR_HEADER_SPACE:
      if (!level &&
          near_duration(duration, profile->header_mark_us, profile->header_tolerance_us)) {
        if (rx->header_count >= profile->header_pairs)
          pair_start_data(rx, profile);
        else
          rx->step = PAIR_HEADER_MARK;
      } else {
        pair_reset(rx);
      }
      break;
    case PAIR_HEADER_MARK:
      if (level && near_duration(duration, profile->header_mark_us, profile->header_tolerance_us)) {
        ++rx->header_count;
        rx->step = PAIR_HEADER_SPACE;
      } else {
        pair_reset(rx);
      }
      break;
    case PAIR_DATA_MARK:
      if (!level) {
        if (rx->start_seen && rx->mark_us != 0) {
          if (near_duration(rx->mark_us, profile->short_us, profile->tolerance_us) &&
              near_duration(duration, profile->short_us, profile->tolerance_us)) {
            pair_append_bit(rx, false);
          } else if (near_duration(rx->mark_us, profile->long_us, profile->tolerance_us) &&
                     near_duration(duration, profile->long_us, profile->tolerance_us)) {
            pair_append_bit(rx, true);
          } else {
            pair_reset(rx);
            break;
          }
          rx->mark_us = 0;
          rx->step = PAIR_DATA_MARK;
        } else if (profile->has_start && !rx->start_seen &&
                   near_duration(rx->mark_us, profile->start_us, profile->tolerance_us) &&
                   near_duration(duration, profile->start_us, profile->tolerance_us)) {
          rx->start_seen = true;
          rx->mark_us = 0;
          rx->step = PAIR_DATA_MARK;
        } else {
          pair_reset(rx);
        }
      } else if (duration >= profile->stop_us && rx->bit_count >= profile->min_bits) {
        pair_emit(rx, profile);
      } else if (duration < profile->stop_us &&
                 (near_duration(duration, profile->short_us, profile->tolerance_us) ||
                  near_duration(duration, profile->long_us, profile->tolerance_us))) {
        rx->mark_us = duration;
        rx->step = PAIR_DATA_SPACE;
      } else {
        pair_reset(rx);
      }
      break;
    case PAIR_DATA_SPACE:
      if (!level) {
        if (profile->has_start && !rx->start_seen &&
            near_duration(rx->mark_us, profile->start_us, profile->tolerance_us) &&
            near_duration(duration, profile->start_us, profile->tolerance_us)) {
          rx->start_seen = true;
          pair_append_bit(rx, profile->start_is_bit);
          rx->mark_us = 0;
          rx->step = PAIR_DATA_MARK;
        } else if (rx->start_seen &&
                   near_duration(rx->mark_us, profile->short_us, profile->tolerance_us) &&
                   near_duration(duration, profile->short_us, profile->tolerance_us)) {
          pair_append_bit(rx, false);
          rx->mark_us = 0;
          rx->step = PAIR_DATA_MARK;
        } else if (rx->start_seen &&
                   near_duration(rx->mark_us, profile->long_us, profile->tolerance_us) &&
                   near_duration(duration, profile->long_us, profile->tolerance_us)) {
          pair_append_bit(rx, true);
          rx->mark_us = 0;
          rx->step = PAIR_DATA_MARK;
        } else {
          pair_reset(rx);
        }
      } else {
        pair_reset(rx);
      }
      break;
  }
}

static void feed_star_line(void *context, bool level, uint32_t duration) {
  pair_feed_with_profile(context, &STAR_PROFILE, level, duration);
}

static void feed_kia(void *context, bool level, uint32_t duration) {
  pair_feed_with_profile(context, &KIA_PROFILE, level, duration);
}

static void feed_scher_khan(void *context, bool level, uint32_t duration) {
  pair_feed_with_profile(context, &SCHER_PROFILE, level, duration);
}

static bool pair_is_valid_bit_count(const subghz_pair_profile_t *profile, uint16_t bit_count) {
  if (profile->kind == PAIR_SCHER_KHAN)
    return bit_count == 35U || bit_count == 51U || bit_count == 57U || bit_count == 63U ||
           bit_count == 64U || bit_count == 81U || bit_count == 82U;
  return bit_count == profile->min_bits;
}

static esp_err_t
pair_load_profile(void *context, subghz_fields_t *fields, const subghz_pair_profile_t *profile) {
  subghz_pair_rx_t *rx = context;
  uint32_t bit_count = 0;
  uint8_t key[PAIR_KEY_BYTES];
  if (!subghz_fields_rewind(fields) || !subghz_fields_read_uint32(fields, "Bit", &bit_count, 1) ||
      bit_count > PAIR_MAX_BITS || !pair_is_valid_bit_count(profile, (uint16_t)bit_count))
    return ESP_ERR_INVALID_ARG;
  size_t key_bytes = ((size_t)bit_count + 7U) / 8U;
  if (!subghz_fields_read_hex(fields, "Key", key, key_bytes) ||
      !pair_bytes_to_bits(key, key_bytes, (uint16_t)bit_count, rx->bits))
    return ESP_ERR_INVALID_ARG;
  rx->kind = profile->kind;
  rx->bit_count = (uint16_t)bit_count;
  pair_decode_fields(rx);
  return ESP_OK;
}

static esp_err_t load_star_line(void *context, subghz_fields_t *fields) {
  return pair_load_profile(context, fields, &STAR_PROFILE);
}

static esp_err_t load_kia(void *context, subghz_fields_t *fields) {
  return pair_load_profile(context, fields, &KIA_PROFILE);
}

static esp_err_t load_scher_khan(void *context, subghz_fields_t *fields) {
  return pair_load_profile(context, fields, &SCHER_PROFILE);
}

static esp_err_t pair_save(void *context, subghz_fields_t *fields) {
  subghz_pair_rx_t *rx = context;
  uint8_t key[PAIR_KEY_BYTES];
  uint32_t bit_count = rx->bit_count;
  pair_bits_to_bytes(rx->bits, rx->bit_count, key, (rx->bit_count + 7U) / 8U);
  if (!subghz_fields_write_string(fields, "Protocol", rx->base.frame.protocol_name) ||
      !subghz_fields_write_uint32(fields, "Bit", &bit_count, 1) ||
      !subghz_fields_write_hex(fields, "Key", key, (rx->bit_count + 7U) / 8U))
    return ESP_ERR_INVALID_SIZE;

  if (rx->kind == PAIR_STAR_LINE) {
    uint64_t reversed = subghz_keeloq_reverse64(rx->base.frame.data);
    uint32_t fix = (uint32_t)(reversed >> 32U);
    uint32_t hop = (uint32_t)reversed;
    uint32_t serial = rx->base.frame.serial;
    uint32_t button = rx->base.frame.btn;
    uint32_t count = rx->base.frame.cnt;
    const char *manufacturer = "Unknown";
    keeloq_result_t result = {0};
    if (subghz_keeloq_decode_key(rx->base.frame.data, &result))
      manufacturer = result.mfname;
    if (!subghz_fields_write_uint32(fields, "Fix", &fix, 1) ||
        !subghz_fields_write_uint32(fields, "Hop", &hop, 1) ||
        !subghz_fields_write_uint32(fields, "Serial", &serial, 1) ||
        !subghz_fields_write_uint32(fields, "Btn", &button, 1) ||
        !subghz_fields_write_uint32(fields, "Cnt", &count, 1) ||
        !subghz_fields_write_string(fields, "Manufacture", manufacturer))
      return ESP_ERR_INVALID_SIZE;
  } else if (rx->kind == PAIR_KIA) {
    uint32_t serial = rx->base.frame.serial;
    uint32_t button = rx->base.frame.btn;
    uint32_t count = rx->base.frame.cnt;
    if (!subghz_fields_write_uint32(fields, "Serial", &serial, 1) ||
        !subghz_fields_write_uint32(fields, "Btn", &button, 1) ||
        !subghz_fields_write_uint32(fields, "Cnt", &count, 1))
      return ESP_ERR_INVALID_SIZE;
  } else {
    const char *type = "Unknown";
    if (rx->bit_count == 35U)
      type = "MAGIC CODE, Static";
    else if (rx->bit_count == 51U)
      type = "MAGIC CODE, Dynamic";
    else if (rx->bit_count == 57U)
      type = "MAGIC CODE PRO/PRO2";
    else if (rx->bit_count == 63U)
      type = "MAGIC CODE, Response";
    else if (rx->bit_count == 64U)
      type = "MAGICAR, Response";
    else if (rx->bit_count == 81U || rx->bit_count == 82U)
      type = "MAGIC CODE PRO, Response";
    uint32_t serial = rx->base.frame.serial;
    uint32_t button = rx->base.frame.btn;
    uint32_t count = rx->base.frame.cnt;
    if (!subghz_fields_write_string(fields, "Type", type) ||
        !subghz_fields_write_uint32(fields, "Serial", &serial, 1) ||
        !subghz_fields_write_uint32(fields, "Btn", &button, 1) ||
        !subghz_fields_write_uint32(fields, "Cnt", &count, 1))
      return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

static esp_err_t
pair_prepare_profile(void *context, subghz_fields_t *fields, const subghz_pair_profile_t *profile) {
  subghz_pair_tx_t *tx = context;
  uint32_t bit_count = 0;
  uint8_t key[PAIR_KEY_BYTES];
  size_t key_bytes;
  if (!subghz_fields_rewind(fields) || !subghz_fields_read_uint32(fields, "Bit", &bit_count, 1) ||
      bit_count > PAIR_MAX_BITS || !pair_is_valid_bit_count(profile, (uint16_t)bit_count))
    return ESP_ERR_INVALID_ARG;
  key_bytes = ((size_t)bit_count + 7U) / 8U;
  if (!subghz_fields_read_hex(fields, "Key", key, key_bytes) ||
      !pair_bytes_to_bits(key, key_bytes, (uint16_t)bit_count, tx->bits))
    return ESP_ERR_INVALID_ARG;
  tx->bit_count = (uint16_t)bit_count;
  tx->kind = profile->kind;

  uint32_t repeat = 1;
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Repeat", &repeat, 1);
  if (repeat == 0)
    return ESP_ERR_INVALID_ARG;
  tx->base.tx.repeat = repeat;
  tx->base.tx.front = 0;
  tx->base.tx.size_upload = PAIR_UPLOAD_CAPACITY;
  size_t index = 0;
  for (uint8_t pair = 0; pair < profile->header_pairs; ++pair) {
    tx->base.tx.upload[index++] = subghz_pulse_make(true, profile->header_mark_us);
    tx->base.tx.upload[index++] = subghz_pulse_make(false, profile->header_mark_us);
  }
  uint16_t start_index = 0;
  if (profile->has_start) {
    if (!profile->start_is_bit && tx->bits[0] != 0)
      return ESP_ERR_INVALID_ARG;
    if (profile->start_is_bit && tx->bits[0] != 1)
      return ESP_ERR_INVALID_ARG;
    tx->base.tx.upload[index++] = subghz_pulse_make(true, profile->start_us);
    tx->base.tx.upload[index++] = subghz_pulse_make(false, profile->start_us);
    start_index = 1;
  }
  for (uint16_t bit = start_index; bit < tx->bit_count; ++bit) {
    uint32_t duration = tx->bits[bit] ? profile->long_us : profile->short_us;
    tx->base.tx.upload[index++] = subghz_pulse_make(true, duration);
    tx->base.tx.upload[index++] = subghz_pulse_make(false, duration);
  }
  tx->base.tx.upload[index++] = subghz_pulse_make(true, profile->stop_us);
  tx->base.tx.upload[index++] = subghz_pulse_make(false, PAIR_GUARD_US);
  tx->base.tx.size_upload = index;
  tx->base.tx.is_running = true;
  return ESP_OK;
}

static esp_err_t prepare_star_line(void *context, subghz_fields_t *fields) {
  return pair_prepare_profile(context, fields, &STAR_PROFILE);
}

static esp_err_t prepare_kia(void *context, subghz_fields_t *fields) {
  return pair_prepare_profile(context, fields, &KIA_PROFILE);
}

static esp_err_t prepare_scher_khan(void *context, subghz_fields_t *fields) {
  return pair_prepare_profile(context, fields, &SCHER_PROFILE);
}

static void pair_describe(void *context, subghz_text_t *text) {
  subghz_pair_rx_t *rx = context;
  const char *type = "Unknown";
  if (rx->kind == PAIR_STAR_LINE)
    type = "KeeLoq rolling code";
  else if (rx->kind == PAIR_KIA)
    type = "KIA Seed rolling code";
  else if (rx->kind == PAIR_SCHER_KHAN) {
    if (rx->bit_count == 35U)
      type = "MAGIC CODE, Static";
    else if (rx->bit_count == 51U)
      type = "MAGIC CODE, Dynamic";
    else if (rx->bit_count == 57U)
      type = "MAGIC CODE PRO/PRO2";
    else if (rx->bit_count == 63U)
      type = "MAGIC CODE, Response";
    else if (rx->bit_count == 64U)
      type = "MAGICAR, Response";
    else if (rx->bit_count == 81U || rx->bit_count == 82U)
      type = "MAGIC CODE PRO, Response";
  }
  subghz_text_printf(text,
                     "%s %ubits\nType: %s\nSerial: 0x%lX\nBtn: %u\nCnt: 0x%lX",
                     rx->base.frame.protocol_name,
                     (unsigned)rx->bit_count,
                     type,
                     (unsigned long)rx->base.frame.serial,
                     (unsigned)rx->base.frame.btn,
                     (unsigned long)rx->base.frame.cnt);
}

static const subghz_timing_t STAR_TIMING = {
    .te_short = STAR_SHORT_US,
    .te_long = STAR_LONG_US,
    .te_delta = STAR_TOLERANCE_US,
    .frame_bits = STAR_BITS,
};
static const subghz_timing_t KIA_TIMING = {
    .te_short = KIA_SHORT_US,
    .te_long = KIA_LONG_US,
    .te_delta = KIA_TOLERANCE_US,
    .frame_bits = KIA_BITS,
};
static const subghz_timing_t SCHER_TIMING = {
    .te_short = SCHER_SHORT_US,
    .te_long = SCHER_LONG_US,
    .te_delta = SCHER_TOLERANCE_US,
    .frame_bits = SCHER_MIN_BITS,
};

const subghz_codec_ops_t g_subghz_star_line = {
    .timing = &STAR_TIMING,
    .decoder_size = sizeof(subghz_pair_rx_t),
    .init_rx = pair_init_rx,
    .reset = pair_reset,
    .feed = feed_star_line,
    .save = pair_save,
    .load = load_star_line,
    .describe = pair_describe,
    .encoder_size = sizeof(subghz_pair_tx_t),
    .capacity = PAIR_UPLOAD_CAPACITY,
    .repeat = 1,
    .prepare = prepare_star_line,
};

const subghz_codec_ops_t g_subghz_kia = {
    .timing = &KIA_TIMING,
    .decoder_size = sizeof(subghz_pair_rx_t),
    .init_rx = pair_init_rx,
    .reset = pair_reset,
    .feed = feed_kia,
    .save = pair_save,
    .load = load_kia,
    .describe = pair_describe,
    .encoder_size = sizeof(subghz_pair_tx_t),
    .capacity = PAIR_UPLOAD_CAPACITY,
    .repeat = 1,
    .prepare = prepare_kia,
};

const subghz_codec_ops_t g_subghz_scher_khan = {
    .timing = &SCHER_TIMING,
    .decoder_size = sizeof(subghz_pair_rx_t),
    .init_rx = pair_init_rx,
    .reset = pair_reset,
    .feed = feed_scher_khan,
    .save = pair_save,
    .load = load_scher_khan,
    .describe = pair_describe,
    .encoder_size = sizeof(subghz_pair_tx_t),
    .capacity = PAIR_UPLOAD_CAPACITY,
    .repeat = 1,
    .prepare = prepare_scher_khan,
    .format_bits = NULL,
};
