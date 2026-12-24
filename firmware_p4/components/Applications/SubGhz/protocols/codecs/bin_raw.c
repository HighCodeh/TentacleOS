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
// Upstream 4670a4cbe84a, lib/subghz/protocols/bin_raw.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include <limits.h>

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_BIN_RAW";

#define BIN_RAW_PULSE_CAPACITY    2048
#define BIN_RAW_PAYLOAD_BYTES     512
#define BIN_RAW_MAX_SEGMENTS      20
#define BIN_RAW_BUCKET_COUNT      20
#define BIN_RAW_TE_MIN_COUNT      40
#define BIN_RAW_MIN_PULSES        128
#define BIN_RAW_SAMPLE_LIMIT      512
#define BIN_RAW_TRAILING_PULSES   100
#define BIN_RAW_THRESHOLD_RSSI    -85.0f
#define BIN_RAW_DELTA_RSSI        7.0f
#define BIN_RAW_BUCKET_WEIGHT     0.05f
#define BIN_RAW_BUCKET_TOLERANCE  0.25f
#define BIN_RAW_MIN_GAP_UNITS     10
#define BIN_RAW_MAX_BITS          (BIN_RAW_PAYLOAD_BYTES * CHAR_BIT)
#define BIN_RAW_PREVIEW_BYTES     36
#define BIN_RAW_WORKSPACE_RESERVE 256U

// Leave space for workspace alignment and the rest of the decode job.
#define BIN_RAW_MIN_WORKSPACE \
  (BIN_RAW_PULSE_CAPACITY * (sizeof(int32_t) + sizeof(uint8_t)) + BIN_RAW_WORKSPACE_RESERVE)

static const subghz_timing_t TIMING = {
    .te_short = 30,
    .te_long = 65000,
    .te_delta = 0,
    .frame_bits = 0,
};

typedef enum {
  BIN_RAW_RESET = 0,
  BIN_RAW_WRITE,
  BIN_RAW_BUF_FULL,
  BIN_RAW_NO_PARSE,
} subghz_bin_raw_decoder_step_t;

typedef enum {
  BIN_RAW_TYPE_UNKNOWN = 0,
  BIN_RAW_TYPE_NO_GAP,
  BIN_RAW_TYPE_GAP,
  BIN_RAW_TYPE_GAP_RECURRING,
  BIN_RAW_TYPE_GAP_ROLLING,
  BIN_RAW_TYPE_GAP_UNKNOWN,
} subghz_bin_raw_type_t;

typedef struct {
  uint16_t byte_offset;
  uint16_t bit_count;
} subghz_bin_raw_segment_t;

typedef struct {
  uint8_t *bytes;
  subghz_bin_raw_segment_t segments[BIN_RAW_MAX_SEGMENTS];
} subghz_bin_raw_payload_t;

typedef struct {
  float value;
  uint16_t hits;
} subghz_bin_raw_bucket_t;

typedef struct {
  subghz_codec_state_t state;
  int32_t *pulses;
  subghz_bin_raw_payload_t payload;
  size_t pulse_count;
  float threshold_dbm;
} subghz_bin_raw_rx_t;

typedef struct {
  subghz_codec_state_t state;
  subghz_bin_raw_payload_t payload;
} subghz_bin_raw_tx_t;

static uint16_t bytes_for_bits(uint16_t bit_count) {
  return (bit_count + CHAR_BIT - 1) / CHAR_BIT;
}

static esp_err_t read_payload(subghz_fields_t *fields,
                              subghz_codec_state_t *state,
                              subghz_bin_raw_payload_t *payload) {
  uint32_t bits;
  if (!subghz_fields_rewind(fields) || !subghz_fields_read_uint32(fields, "Bit", &bits, 1) ||
      !subghz_fields_read_uint32(fields, "TE", &state->te, 1)) {
    return ESP_ERR_INVALID_ARG;
  }
  state->frame.data_count_bit = (uint16_t)bits;
  memset(payload->segments, 0, sizeof(payload->segments));

  // Keep the complete prefix when a trailing segment is incomplete or exceeds the file limits.
  uint16_t offset = 0;
  for (size_t i = 0; i < BIN_RAW_MAX_SEGMENTS; ++i) {
    if (!subghz_fields_read_uint32(fields, "Bit_RAW", &bits, 1))
      break;
    uint16_t size = bytes_for_bits((uint16_t)bits);
    if (size > BIN_RAW_PAYLOAD_BYTES - offset ||
        !subghz_fields_read_hex(fields, "Data_RAW", payload->bytes + offset, size))
      break;
    payload->segments[i] =
        (subghz_bin_raw_segment_t){.byte_offset = offset, .bit_count = (uint16_t)bits};
    offset += size;
  }
  return ESP_OK;
}

static void build_waveform(subghz_bin_raw_tx_t *instance) {
  // Each file segment is right-aligned. Pack its significant bits into one continuous stream.
  subghz_bin_raw_payload_t *payload = &instance->payload;
  size_t written = 0;
  for (size_t i = 0; i < BIN_RAW_MAX_SEGMENTS; ++i) {
    const subghz_bin_raw_segment_t *segment = &payload->segments[i];
    if (segment->bit_count == 0)
      break;
    size_t end = (segment->byte_offset + bytes_for_bits(segment->bit_count)) * CHAR_BIT;
    for (size_t bit = end - segment->bit_count; bit < end; ++bit) {
      bool value = subghz_bits_get_bit_array(payload->bytes, bit);
      subghz_bits_set_bit_array(value, payload->bytes, written++, BIN_RAW_PAYLOAD_BYTES);
    }
  }
  instance->state.tx.size_upload =
      subghz_bits_pack(payload->bytes, written, &instance->state.tx, instance->state.te);
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_bin_raw_tx_t *instance = context;
  esp_err_t error = read_payload(fields, &instance->state, &instance->payload);
  if (error != ESP_OK)
    return error;
  if (!subghz_fields_rewind(fields))
    return ESP_ERR_INVALID_ARG;
  subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);
  build_waveform(instance);
  instance->state.tx.is_running = true;
  return ESP_OK;
}

static void reset(void *context) {
  subghz_bin_raw_rx_t *instance = context;

  instance->state.rx.step = BIN_RAW_NO_PARSE;
  instance->pulse_count = 0;
}

static bool rx_buffers(subghz_bin_raw_rx_t *instance) {
  if (instance->pulses != NULL)
    return true;
  if (subghz_workspace_available() < BIN_RAW_MIN_WORKSPACE) {
    return false;
  }
  instance->pulses = subghz_workspace_alloc(BIN_RAW_PULSE_CAPACITY * sizeof(int32_t));
  instance->payload.bytes = subghz_workspace_alloc(BIN_RAW_PULSE_CAPACITY * sizeof(uint8_t));
  return true;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_bin_raw_rx_t *instance = context;

  if ((instance->state.rx.step == BIN_RAW_WRITE) && (instance->pulses != NULL)) {
    if (instance->pulse_count == BIN_RAW_PULSE_CAPACITY) {
      instance->state.rx.step = BIN_RAW_BUF_FULL;
    } else {
      instance->pulses[instance->pulse_count++] = (level ? duration : -duration);
    }
  }
}

static bool classify_burst(subghz_bin_raw_rx_t *instance) {
  subghz_bin_raw_bucket_t buckets[BIN_RAW_BUCKET_COUNT] = {0};
  subghz_bin_raw_segment_t *segments = instance->payload.segments;
  uint8_t *bytes = instance->payload.bytes;
  uint16_t segment_count = 0;
  memset(segments, 0, sizeof(instance->payload.segments));

  // Short captures often end in noise. The minimum burst length covers the excluded tail.
  const size_t samples = instance->pulse_count < BIN_RAW_SAMPLE_LIMIT
                             ? instance->pulse_count - BIN_RAW_TRAILING_PULSES
                             : BIN_RAW_SAMPLE_LIMIT;
  for (size_t i = 0; i < samples; ++i) {
    float duration = (float)abs(instance->pulses[i]);
    for (size_t k = 0; k < BIN_RAW_BUCKET_COUNT; ++k) {
      subghz_bin_raw_bucket_t *bucket = &buckets[k];
      if (bucket->hits == 0) {
        bucket->value = duration;
      } else if (DURATION_DIFF(duration, bucket->value) <
                 bucket->value * BIN_RAW_BUCKET_TOLERANCE) {
        bucket->value += (duration - bucket->value) * BIN_RAW_BUCKET_WEIGHT;
      } else {
        continue;
      }
      ++bucket->hits;
      break;
    }
  }

  instance->state.te = TIMING.te_long * 2;

  size_t gap_index = 0;
  uint16_t gap_delta = 0;
  uint32_t gap = 0;
  subghz_bin_raw_type_t bin_raw_type = BIN_RAW_TYPE_UNKNOWN;

  // Preserve whole-microsecond truncation when a bucket moves down in frequency.
  bool swap = true;
  while (swap) {
    swap = false;
    for (size_t i = 1; i < BIN_RAW_BUCKET_COUNT; i++) {
      if (buckets[i].hits > buckets[i - 1].hits) {
        uint32_t data = buckets[i - 1].value;
        uint32_t count = buckets[i - 1].hits;
        buckets[i - 1].value = buckets[i].value;
        buckets[i - 1].hits = buckets[i].hits;
        buckets[i].value = data;
        buckets[i].hits = count;
        swap = true;
      }
    }
  }

  if ((buckets[0].hits > BIN_RAW_TE_MIN_COUNT) && (buckets[1].hits == 0)) {
    instance->state.te = (uint32_t)buckets[0].value;
  } else {
    if ((buckets[0].hits < BIN_RAW_TE_MIN_COUNT) || (buckets[1].hits < (BIN_RAW_TE_MIN_COUNT >> 1)))
      return false;
    if (buckets[0].value > buckets[1].value) {
      uint32_t data = buckets[1].value;
      buckets[0].value = buckets[1].value;
      buckets[1].value = data;
    }

    bool te_ok = false;
    // Look for a common time unit shared by the two most frequent durations.
    for (uint8_t k = 1; k < 5; k++) {
      float delta = (buckets[1].value / (buckets[0].value / k));

      delta -= (uint32_t)delta;

      if ((delta < 0.20f) || (delta > 0.80f)) {
        instance->state.te = (uint32_t)buckets[0].value / k;

        te_ok = true;
        break;
      }
    }
    if (!te_ok) {
      return false;
    }

    for (size_t k = 2; k < BIN_RAW_BUCKET_COUNT; k++) {
      if ((buckets[k].hits > 2) && (buckets[k].value > gap)) {
        gap = (uint32_t)buckets[k].value;
        gap_delta = gap / 5; // calculate 20% deviation from ideal value
      }
    }

    if (gap / instance->state.te < BIN_RAW_MIN_GAP_UNITS) {
      bin_raw_type = BIN_RAW_TYPE_NO_GAP;
    } else {
      bin_raw_type = BIN_RAW_TYPE_GAP;
      gap_index = instance->pulse_count - 1;
      while (gap_index > 0 &&
             DURATION_DIFF(abs(instance->pulses[gap_index]), (int32_t)gap) > gap_delta) {
        --gap_index;
      }
    }
  }

  // Work backwards from the last gap so each segment ends on a byte boundary.
  if (bin_raw_type == BIN_RAW_TYPE_GAP) {
    size_t bit_offset = BIN_RAW_MAX_BITS;
    uint16_t bit_count = 0;
    while (gap_index > 0) {
      int32_t pulse = instance->pulses[--gap_index];
      int32_t units = (int32_t)roundf((float)pulse / instance->state.te);
      if (units == 0)
        ++bit_count;
      for (size_t i = 0; i < (size_t)abs(units); ++i) {
        ++bit_count;
        if (bit_offset == 0)
          break;
        subghz_bits_set_bit_array(units > 0, bytes, --bit_offset, BIN_RAW_PAYLOAD_BYTES);
      }
      if (DURATION_DIFF(abs(pulse), (int32_t)gap) < gap_delta) {
        segments[segment_count].byte_offset = bit_offset / CHAR_BIT;
        segments[segment_count++].bit_count = bit_count;
        bit_count = 0;
        if (segment_count == BIN_RAW_MAX_SEGMENTS)
          break;
        bit_offset -= bit_offset % CHAR_BIT;
      }
    }
    if (segment_count != BIN_RAW_MAX_SEGMENTS && bit_offset != 0) {
      segments[segment_count].byte_offset = bit_offset / CHAR_BIT;
      segments[segment_count++].bit_count = bit_count;
    }

    // Reuse the duration buckets for segment lengths in bits.
    memset(buckets, 0x00, sizeof(buckets));

    for (size_t i = 0; i < segment_count; i++) {
      for (size_t k = 0; k < BIN_RAW_BUCKET_COUNT; k++) {
        if (buckets[k].hits == 0) {
          buckets[k].value = segments[i].bit_count;
          buckets[k].hits++;
          break;
        } else if (segments[i].bit_count == (uint16_t)buckets[k].value) {
          buckets[k].hits++;
          break;
        }
      }
    }

    int32_t repeated_bits = 0;
    for (size_t i = 0; i < BIN_RAW_BUCKET_COUNT; i++) {
      if ((buckets[i].hits > 1) && (repeated_bits < buckets[i].hits))
        repeated_bits = (int32_t)buckets[i].value;
    }

    if (repeated_bits != 0) {
      for (uint16_t i = 0; i < segment_count - 1; i++) {
        if (segments[i].bit_count == repeated_bits && segments[i + 1].bit_count == repeated_bits) {
          uint16_t byte_count = bytes_for_bits(segments[i].bit_count);
          if (memcmp(bytes + segments[i].byte_offset,
                     bytes + segments[i + 1].byte_offset,
                     byte_count - 1) == 0) {
            segments[0] = segments[i];
            segments[1] = (subghz_bin_raw_segment_t){0};
            bin_raw_type = BIN_RAW_TYPE_GAP_RECURRING;
            break;
          }
        }
      }
    }

    if (bin_raw_type == BIN_RAW_TYPE_GAP) {
      // Test pairs of neighboring segments for a longer repeating sequence.
      for (uint16_t i = 0; i < segment_count - 2 && bin_raw_type == BIN_RAW_TYPE_GAP; i++) {
        uint16_t byte_count = bytes_for_bits(segments[i].bit_count);
        for (uint16_t y = i + 1; y < segment_count - 1; y++) {
          if (byte_count == bytes_for_bits(segments[y].bit_count)) {
            if ((memcmp(bytes + segments[i].byte_offset,
                        bytes + segments[y].byte_offset,
                        byte_count - 1) == 0) &&
                (memcmp(bytes + segments[i + 1].byte_offset,
                        bytes + segments[y + 1].byte_offset,
                        byte_count - 1) == 0)) {
              subghz_bin_raw_segment_t saved[BIN_RAW_MAX_SEGMENTS];
              memcpy(saved, segments, sizeof(saved));
              memset(segments, 0, sizeof(saved));
              for (size_t index = i; index < y; ++index) {
                segments[index - i] = saved[y - index - 1];
              }
              bin_raw_type = BIN_RAW_TYPE_GAP_ROLLING;
              break;
            }
          }
        }
      }
    }
    if (bin_raw_type == BIN_RAW_TYPE_GAP && repeated_bits != 0) {
      subghz_bin_raw_segment_t saved[BIN_RAW_MAX_SEGMENTS];
      memcpy(saved, segments, sizeof(saved));
      memset(segments, 0, sizeof(saved));
      uint16_t byte_count = bytes_for_bits(repeated_bits);
      size_t index = 0;
      for (size_t i = BIN_RAW_MAX_SEGMENTS; i > 0; --i) {
        if (bytes_for_bits(saved[i - 1].bit_count) == byte_count) {
          segments[index++] = saved[i - 1];
          bin_raw_type = BIN_RAW_TYPE_GAP_UNKNOWN;
        }
      }
    }
    return bin_raw_type != BIN_RAW_TYPE_GAP;
  }

  size_t bit_count = 0;
  for (size_t i = 0; i < instance->pulse_count && bit_count < BIN_RAW_MAX_BITS; ++i) {
    int32_t units = (int32_t)roundf((float)instance->pulses[i] / instance->state.te);
    if (units == 0)
      break;
    for (size_t k = 0; k < (size_t)abs(units) && bit_count < BIN_RAW_MAX_BITS; ++k) {
      subghz_bits_set_bit_array(units > 0, bytes, bit_count++, BIN_RAW_PAYLOAD_BYTES);
    }
  }

  uint16_t byte_count = bytes_for_bits(bit_count);
  bool has_mark = false;
  for (size_t i = 0; i < byte_count; ++i) {
    if (bytes[i] != 0) {
      has_mark = true;
      break;
    }
  }
  if (!has_mark)
    return false;

  // The file stores a partial leading byte with padding on the left.
  uint8_t padding = byte_count * CHAR_BIT - bit_count;
  for (size_t i = byte_count - 1; i > 0; --i) {
    bytes[i] = (bytes[i - 1] << (CHAR_BIT - padding)) | (bytes[i] >> padding);
  }
  bytes[0] >>= padding;
  segments[0].bit_count = bit_count;
  return true;
}

static void burst(void *context, float rssi) {
  subghz_bin_raw_rx_t *instance = context;

  switch (instance->state.rx.step) {
    case BIN_RAW_RESET:
      if (rssi > (instance->threshold_dbm + BIN_RAW_DELTA_RSSI)) {
        if (!rx_buffers(instance))
          break;
        instance->pulse_count = 0;
        memset(instance->pulses, 0x00, BIN_RAW_PULSE_CAPACITY * sizeof(int32_t));
        memset(instance->payload.bytes, 0x00, BIN_RAW_PULSE_CAPACITY * sizeof(uint8_t));
        instance->state.rx.step = BIN_RAW_WRITE;
      } else {
        instance->threshold_dbm += (rssi - instance->threshold_dbm) * 0.2f;
      }
      break;

    case BIN_RAW_BUF_FULL:
    case BIN_RAW_WRITE:
      if (rssi < instance->threshold_dbm + BIN_RAW_DELTA_RSSI) {
        instance->state.rx.step = BIN_RAW_RESET;
        instance->state.frame.data_count_bit = 0;
        if (instance->pulse_count >= BIN_RAW_MIN_PULSES && classify_burst(instance)) {
          for (size_t i = 0; i < BIN_RAW_MAX_SEGMENTS; ++i) {
            uint16_t bits = instance->payload.segments[i].bit_count;
            if (bits == 0)
              break;
            instance->state.frame.data_count_bit += bits;
          }
          subghz_codec_emit(&instance->state);
        }
      }
      break;

    default:
      if (rssi < instance->threshold_dbm + BIN_RAW_DELTA_RSSI) {
        instance->state.rx.step = BIN_RAW_RESET;
      }
      break;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_bin_raw_rx_t *instance = context;
  if (instance->payload.bytes == NULL)
    return ESP_ERR_INVALID_ARG;

  esp_err_t res =
      subghz_fields_write_string(fields, "Protocol", instance->state.frame.protocol_name)
          ? ESP_OK
          : ESP_ERR_INVALID_SIZE;
  if (res != ESP_OK)
    return res;
  res = ESP_ERR_INVALID_ARG;
  do {
    uint32_t temp = instance->state.frame.data_count_bit;
    if (!subghz_fields_write_uint32(fields, "Bit", &temp, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    if (!subghz_fields_write_uint32(fields, "TE", &instance->state.te, 1)) {
      res = ESP_ERR_INVALID_ARG;
      break;
    }

    uint16_t i = 0;
    while (i < BIN_RAW_MAX_SEGMENTS && instance->payload.segments[i].bit_count != 0) {
      const subghz_bin_raw_segment_t *segment = &instance->payload.segments[i];
      temp = segment->bit_count;
      if (!subghz_fields_write_uint32(fields, "Bit_RAW", &temp, 1)) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }
      if (!subghz_fields_write_hex(fields,
                                   "Data_RAW",
                                   instance->payload.bytes + segment->byte_offset,
                                   bytes_for_bits(segment->bit_count))) {
        res = ESP_ERR_INVALID_ARG;
        break;
      }
      i++;
    }

    res = ESP_OK;
  } while (false);
  return res;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_bin_raw_rx_t *instance = context;
  if (!rx_buffers(instance))
    return ESP_ERR_INVALID_ARG;
  return read_payload(fields, &instance->state, &instance->payload);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_bin_raw_rx_t *instance = context;
  if (instance->payload.bytes == NULL)
    return;
  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit);

  uint16_t byte_count = bytes_for_bits(instance->state.frame.data_count_bit);
  for (size_t i = 0; i < byte_count && i < BIN_RAW_PREVIEW_BYTES; ++i) {
    subghz_text_cat_printf(output, "%02X", instance->payload.bytes[i]);
  }

  subghz_text_cat_printf(output, "\r\nTe:%luus\r\n", instance->state.te);
}

static void init_rx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_bin_raw_rx_t *instance = context;
  instance->threshold_dbm = BIN_RAW_THRESHOLD_RSSI;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_bin_raw_tx_t *instance = context;
  instance->payload.bytes = subghz_workspace_alloc(instance->state.tx.size_upload);
}

const subghz_codec_ops_t g_subghz_bin_raw = {
    .decoder_size = sizeof(subghz_bin_raw_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_bin_raw_tx_t),
    .capacity = BIN_RAW_PAYLOAD_BYTES * 5,
    .repeat = 3,
    .init_tx = init_tx,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .burst = burst,
    .prepare = prepare,
};
