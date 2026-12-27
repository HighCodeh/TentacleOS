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

// Frame and timing fields adapted from RogueMaster / Flipper Zero contributors (GPLv3).
// Upstream 4670a4cbe84a, lib/subghz/blocks/generic.h and const.h.
// Modified for TentacleOS on 2026-12-23. See docs/SubGhz/codecs.md#credits and codecs/LICENSE.

#ifndef SUBGHZ_CODEC_H
#define SUBGHZ_CODEC_H

#include "subghz_protocol_decoder.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"

#include "subghz_bits.h"
#include "subghz_fields.h"
#include "subghz_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUBGHZ_COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))
#define SUBGHZ_MIN(a, b)       ((a) < (b) ? (a) : (b))

typedef struct {
  uint16_t te_long;
  uint16_t te_short;
  uint16_t te_delta;
  uint8_t frame_bits;
} subghz_timing_t;

typedef struct {
  const char *protocol_name;
  uint64_t data;
  uint64_t data_2;
  uint32_t serial;
  uint16_t data_count_bit;
  uint8_t btn;
  uint8_t saved_button;
  uint32_t cnt;
  uint8_t cnt_2;
  uint32_t seed;
} subghz_frame_t;

typedef struct subghz_decode_job subghz_decode_job_t;

// First member of each codec's private state. RX and TX never share an instance.
typedef struct {
  subghz_frame_t frame;
  uint32_t te;
  union {
    subghz_parser_t rx;
    subghz_waveform_t tx;
  };
  subghz_decode_job_t *job;
} subghz_codec_state_t;

typedef bool (*subghz_build_cb_t)(void *instance);
typedef struct {
  const subghz_timing_t *timing;
  size_t decoder_size;
  void (*init_rx)(void *context, subghz_keys_t *keys);
  void (*reset)(void *context);
  void (*feed)(void *context, bool level, uint32_t duration);
  void (*burst)(void *context, float rssi);
  esp_err_t (*save)(void *context, subghz_fields_t *fields);
  esp_err_t (*load)(void *context, subghz_fields_t *fields);
  void (*describe)(void *context, subghz_text_t *text);
  size_t encoder_size;
  size_t capacity;
  uint32_t repeat;
  void (*init_tx)(void *context, subghz_keys_t *keys);
  subghz_build_cb_t build;
  esp_err_t (*prepare)(void *context, subghz_fields_t *fields);
  subghz_pulse_t (*next)(void *context);
  const uint8_t *format_bits; // Zero-terminated widths for framing-only receivers.
} subghz_codec_ops_t;

typedef struct {
  subghz_protocol_t protocol;
  bool is_dynamic;
  const subghz_codec_ops_t *ops;
} subghz_codec_t;

size_t subghz_codec_count(void);
const subghz_codec_t *subghz_codec_at(size_t index);
const subghz_codec_t *subghz_codec_find(const char *name);

esp_err_t subghz_codec_decode_named(const char *name,
                                    const int32_t *pulses,
                                    size_t count,
                                    subghz_data_t *out_data);
void subghz_codec_emit(subghz_codec_state_t *state);

esp_err_t subghz_frame_write_key(const subghz_frame_t *frame,
                                 subghz_fields_t *fields,
                                 const uint8_t *key,
                                 size_t key_size);
esp_err_t subghz_frame_read_key(subghz_frame_t *frame,
                                subghz_fields_t *fields,
                                uint8_t *key,
                                size_t key_size);
esp_err_t subghz_frame_write(subghz_frame_t *frame, subghz_fields_t *fields);
esp_err_t subghz_frame_read(subghz_frame_t *frame, subghz_fields_t *fields);
esp_err_t subghz_frame_read_bits(subghz_frame_t *frame, subghz_fields_t *fields, uint16_t bits);
esp_err_t subghz_frame_save(void *context, subghz_fields_t *fields);
esp_err_t subghz_frame_save_te(void *context, subghz_fields_t *fields);
esp_err_t subghz_frame_load_te(void *context, subghz_fields_t *fields, uint16_t bits);
esp_err_t subghz_frame_save_pair(void *context, subghz_fields_t *fields);
esp_err_t
subghz_frame_append_data(esp_err_t status, subghz_frame_t *frame, subghz_fields_t *fields);
esp_err_t subghz_frame_prepare(void *context,
                               subghz_fields_t *fields,
                               uint16_t bits,
                               subghz_build_cb_t build);

#ifdef __cplusplus
}
#endif

#endif
