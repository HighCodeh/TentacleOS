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
// Upstream 4670a4cbe84a, lib/subghz/protocols/came.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_CAME";

#define SUBGHZ_PROTOCOL_CAME_NAME "CAME"

/*
 * Help
 * https://phreakerclub.com/447
 *
 */

#define CAME_12_COUNT_BIT    12
#define CAME_24_COUNT_BIT    24
#define PRASTEL_25_COUNT_BIT 25
#define PRASTEL_42_COUNT_BIT 42
#define PRASTEL_NAME         "Prastel"
#define AIRFORCE_COUNT_BIT   18
#define AIRFORCE_NAME        "Airforce"

/* CAME 12bit catches most short/long 12 bit remotes, including a Faac TM one running fast
 * (its pulses fit these windows up to Te 395us). Same grammar, same bit count, so tell them
 * apart by the gap that follows the frame, measured in Te: CAME repeats every 47, Faac TM
 * every 35. That ratio carries no clock error, gap and Te come from one oscillator. The last
 * frame of a press is followed by silence instead, so it is not CAME's either. Only frames
 * slower than any CAME remote are tested, 320us nominal against the 340us floor. */
#define CAME_12_FOREIGN_TE_MIN 340 // where Faac TM's long pulse window opens
#define CAME_12_GAP_TE_MIN     42  // CAME repeats every 47 Te
#define CAME_12_GAP_TE_MAX     52

static const subghz_timing_t TIMING = {
    .te_short = 320,
    .te_long = 640,
    .te_delta = 150,
    .frame_bits = 12,
};

typedef enum {
  CAME_RESET = 0,
  CAME_FOUND_START_BIT,
  CAME_SAVE_DURATION,
  CAME_CHECK_DURATION,
} subghz_came_decoder_step_t;

static bool build_waveform(subghz_codec_state_t *instance) {
  uint32_t header_te = 0;
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  switch (instance->frame.data_count_bit) {
    case CAME_24_COUNT_BIT:
    case PRASTEL_42_COUNT_BIT:
      // CAME 24 Bit = 24320 us
      header_te = 76;
      break;
    case CAME_12_COUNT_BIT:
    case AIRFORCE_COUNT_BIT:
      // CAME 12 Bit Original only! and Airforce protocol = 15040 us
      header_te = 47;
      break;
    case PRASTEL_25_COUNT_BIT:
      // PRASTEL = 11520 us
      header_te = 36;
      break;
    default:
      // Some wrong detected protocols, 5120 us
      header_te = 16;
      break;
  }
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * header_te);

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    }
  }
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if (instance->frame.data_count_bit > PRASTEL_42_COUNT_BIT) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static bool is_foreign_12bit(subghz_codec_state_t *instance, uint32_t gap) {
  if (instance->rx.decode_count_bit != CAME_12_COUNT_BIT) {
    return false;
  }
  // start bit plus 3 Te per bit
  uint32_t te = instance->te / (instance->rx.decode_count_bit * 3 + 1);
  if (te < CAME_12_FOREIGN_TE_MIN) {
    return false;
  }
  uint32_t gap_te = gap / te;
  return (gap_te < CAME_12_GAP_TE_MIN) || (gap_te > CAME_12_GAP_TE_MAX);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;
  switch (instance->rx.parser_step) {
    case CAME_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 56) < TIMING.te_delta * 63)) {
        // 17920 us + 7050 us = 24970 us max possible value old one
        // delta = 150 us x 63 = 9450 us + 17920 us = 27370 us max possible value
        // Found header CAME
        // 26700 us or 24000 us max possible values
        instance->rx.parser_step = CAME_FOUND_START_BIT;
      }
      break;
    case CAME_FOUND_START_BIT:
      if (!level) {
        break;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        // Found start bit CAME
        instance->rx.parser_step = CAME_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->te = duration;
      } else {
        instance->rx.parser_step = CAME_RESET;
      }
      break;
    case CAME_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 4)) {
          instance->rx.parser_step = CAME_FOUND_START_BIT;
          if (((instance->rx.decode_count_bit == TIMING.frame_bits) ||
               (instance->rx.decode_count_bit == AIRFORCE_COUNT_BIT) ||
               (instance->rx.decode_count_bit == PRASTEL_25_COUNT_BIT) ||
               /* 42 bit Prastel is a rolling code and lives in prastel.c */
               (instance->rx.decode_count_bit == CAME_24_COUNT_BIT)) &&
              !is_foreign_12bit(instance, duration)) {
            instance->frame.serial = 0x0;
            instance->frame.btn = 0x0;

            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          break;
        }
        instance->rx.te_last = duration;
        instance->te += duration;
        instance->rx.parser_step = CAME_CHECK_DURATION;
      } else {
        instance->rx.parser_step = CAME_RESET;
      }
      break;
    case CAME_CHECK_DURATION:
      if (level) {
        instance->te += duration;
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = CAME_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = CAME_SAVE_DURATION;
        } else
          instance->rx.parser_step = CAME_RESET;
      } else {
        instance->rx.parser_step = CAME_RESET;
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if (instance->frame.data_count_bit > PRASTEL_42_COUNT_BIT) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
  } while (false);
  return ret;
}

static const char *get_variant_name(uint16_t bits) {
  switch (bits) {
    case PRASTEL_25_COUNT_BIT:
    case PRASTEL_42_COUNT_BIT:
      return PRASTEL_NAME;
    case AIRFORCE_COUNT_BIT:
      return AIRFORCE_NAME;
    default:
      return SUBGHZ_PROTOCOL_CAME_NAME;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  uint32_t code_found_lo = instance->frame.data & 0x000003ffffffffff;

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);

  uint32_t code_found_reverse_lo = code_found_reverse & 0x000003ffffffffff;

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%08lX\r\n"
                         "Yek:0x%08lX\r\n",
                         get_variant_name(instance->frame.data_count_bit),
                         instance->frame.data_count_bit,
                         code_found_lo,
                         code_found_reverse_lo);
}

const subghz_codec_ops_t g_subghz_came = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
