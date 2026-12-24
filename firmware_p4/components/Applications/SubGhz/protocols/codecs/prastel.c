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
// Upstream 4670a4cbe84a, lib/subghz/protocols/prastel.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_PRASTEL";

#define SUBGHZ_PROTOCOL_PRASTEL_SERIAL_MASK (0x001FFFFFUL)

/*
 * Prastel 42 bit rolling code.
 *
 * Shares the CAME line coding (320/640 us, 24 ms header) but the 42 bit payload is
 * scrambled and carries a serial, a button and a 16 bit counter, so it lives in its
 * own dynamic protocol. The 25 bit Prastel and 18 bit Airforce frames stay in came.c
 * where they belong - those are static.
 *
 * Payload layout, 7 bytes taken from (data << 2), MSB first:
 *   p[0]     sits outside the 42 bit frame, always zero
 *   p[1]     high nibble carries the top nibble of the serial
 *   p[2]     per remote fixed field; bits 4..6 always read back set, the other 5 bits vary
 *   p[3]     serial, low byte
 *   p[4]     serial nibble | button index
 *   p[5..6]  counter, little endian, plus a parity bit
 *
 * Serial as reported, 21 bits wide (SUBGHZ_PROTOCOL_PRASTEL_SERIAL_MASK):
 *   bits 0..7    p[3]
 *   bits 8..11   p[2] low nibble
 *   bits 12..15  p[1] high nibble
 *   bits 16..19  p[4] high nibble
 *   bit  20      p[2] bit 7
 */

#define PRASTEL_42_COUNT_BIT 42

static const subghz_timing_t TIMING = {
    .te_short = 320,
    .te_long = 640,
    .te_delta = 150,
    .frame_bits = PRASTEL_42_COUNT_BIT,
};

typedef enum {
  PRASTEL_RESET = 0,
  PRASTEL_FOUND_START_BIT,
  PRASTEL_SAVE_DURATION,
  PRASTEL_CHECK_DURATION,
} subghz_prastel_decoder_step_t;

/* ------------------------------------------------------------------------- */
/* Scrambling                                                                 */
/* ------------------------------------------------------------------------- */

static uint8_t reverse_byte(uint8_t v) {
  v = (uint8_t)((v >> 4) | (v << 4));
  v = (uint8_t)(((v & 0xCC) >> 2) | ((v & 0x33) << 2));
  v = (uint8_t)(((v & 0xAA) >> 1) | ((v & 0x55) << 1));
  return v;
}

static uint8_t parity(uint8_t v) {
  v ^= (uint8_t)(v >> 4);
  return (uint8_t)((0x6996u >> (v & 0x0F)) & 1u);
}

static void unscramble(uint8_t p[7]) {
  // three passes of a 40 bit right shift over p[2..6], carrying the bit that falls
  // out of p[6] into the top of p[2] on the next pass
  uint8_t carry = 0;
  for (uint8_t round = 0; round < 3; round++) {
    for (uint8_t i = 2; i <= 6; i++) {
      uint8_t cur = p[i];
      p[i] = (uint8_t)((carry << 7) | (cur >> 1));
      carry = cur & 1;
    }
  }

  p[0] = reverse_byte(p[0]);
  uint8_t t2 = p[2] & 0xDF;
  p[1] = reverse_byte(p[1]);
  p[3] = reverse_byte(p[3]);
  p[4] = reverse_byte(p[4]);
  uint8_t swapped = (uint8_t)((t2 << 4) | (t2 >> 4));
  p[2] = reverse_byte((uint8_t)~swapped);

  uint8_t p6 = p[6];
  p[5] = reverse_byte(p[5]);
  if (p6 & 1)
    p[5] ^= 1;

  // counter: p[5] selects how many times the LCG x = x*21+1 is iterated over p[6]
  uint8_t t = (uint8_t)(((uint8_t)(p[5] * 21) + 1) * 21);
  uint8_t x = reverse_byte(p6);
  uint8_t n = (uint8_t)(t + 1);
  if (n != 0) {
    uint8_t limit = (uint8_t)~t;
    uint8_t i = 0;
    do {
      x = (uint8_t)(x * 21 + 1);
      i++;
    } while (limit > i);
  }
  p[5] = n ^ 0xA7;
  p[6] = x ^ 0x69;
}

static void scramble(uint8_t p[7]) {
  uint8_t n = (uint8_t)(p[5] ^ 0xA7);
  uint8_t x = (uint8_t)(p[6] ^ 0x69);

  for (uint8_t i = 0; n > i; i++) {
    x = (uint8_t)(x * 21 + 1);
  }
  for (uint8_t i = 0; i < 254; i++) {
    n = (uint8_t)(n * 21 + 1);
  }

  const bool flip = (x & 0x80) != 0;

  p[0] = reverse_byte(p[0]);
  p[1] = reverse_byte(p[1]);
  p[3] = reverse_byte(p[3]);
  p[4] = reverse_byte(p[4]);

  if (flip)
    n ^= 1;
  if (p[2] == 0)
    p[2] = 0xF0;
  uint8_t w = (uint8_t)~reverse_byte(p[2]);
  p[2] = (uint8_t)(((w << 4) & 0xD0) | ((w >> 4) & 0x0F));
  p[5] = reverse_byte(n);
  p[6] = reverse_byte(x);

  const uint8_t parity_5 = parity(p[5]);
  const uint8_t parity_6 = parity(p[6]);

  uint8_t carry = 0;
  for (uint8_t round = 0; round < 3; round++) {
    for (int8_t i = 6; i >= 2; i--) {
      uint8_t cur = p[i];
      p[i] = (uint8_t)((cur << 1) | carry);
      carry = (uint8_t)(cur >> 7);
    }
  }

  // bit 2 of the last byte is a parity check over the two counter bytes
  if (parity_5 == parity_6) {
    p[6] &= (uint8_t)~0x04;
  } else {
    p[6] |= 0x04;
  }
}

static void unpack(uint64_t data, uint8_t p[7]) {
  uint64_t payload = ((uint64_t)((data >> 30) & 0xFFF) << 32) | (uint32_t)(data << 2);
  for (uint8_t i = 0; i < 7; i++) {
    p[i] = (uint8_t)(payload >> (0x30u - 8u * i));
  }
}

static uint64_t pack(const uint8_t p[7]) {
  uint64_t payload = 0;
  for (uint8_t i = 0; i < 7; i++) {
    payload |= (uint64_t)p[i] << (0x30u - 8u * i);
  }
  return (payload >> 2) & 0x3FFFFFFFFFFULL;
}

static uint8_t btn_from_raw(uint8_t raw) {
  static const uint8_t btn_map[8] = {0x04, 0x00, 0x00, 0x00, 0x03, 0x00, 0x02, 0x01};

  uint8_t idx = (uint8_t)((raw & 0x0F) - 7);
  return (idx <= 7) ? btn_map[idx] : 0;
}

static uint8_t btn_to_raw(uint8_t btn) {
  static const uint8_t raw_map[5] = {0x00, 0x0E, 0x0D, 0x0B, 0x07};

  return (btn >= 1 && btn <= 4) ? raw_map[btn] : 0;
}

static void remote_controller(subghz_frame_t *instance) {
  uint8_t p[7];
  unpack(instance->data, p);
  unscramble(p);

  // p[0] holds no frame bits, so it is not part of the serial
  instance->serial = (((uint32_t)p[1] & 0xF0) << 8) | p[3] | (((uint32_t)p[4] << 12) & 0xF0000) |
                     (((uint32_t)p[2] & 0x0F) << 8) | (((uint32_t)p[2] & 0x80) << 13);
  instance->btn = btn_from_raw(p[4]);
  instance->cnt = (uint16_t)(p[5] | (p[6] << 8));
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static void gen_data(subghz_frame_t *instance, uint8_t btn, uint16_t cnt) {
  uint8_t p[7];
  unpack(instance->data, p);
  unscramble(p);

  uint8_t raw = btn_to_raw(btn);
  if (raw == 0) {
    raw = p[4] & 0x0F;
  }

  p[4] = (uint8_t)((p[4] & 0xF0) | raw);
  p[5] = (uint8_t)cnt;
  p[6] = (uint8_t)(cnt >> 8);

  scramble(p);

  instance->data = pack(p);
  instance->btn = btn_from_raw(raw);
  instance->cnt = cnt;
}

/* ------------------------------------------------------------------------- */
/* Encoder                                                                    */
/* ------------------------------------------------------------------------- */

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  // Header, same 24320 us as CAME 24 bit
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 76);
  // Start bit
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  // Key data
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
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    remote_controller(&instance->frame);

    uint8_t btn = instance->frame.saved_button;

    int32_t mult = 1;
    if (mult == -0x7FFFFFFF)
      mult = 1;
    if ((instance->frame.cnt + mult) > 0xFFFF) {
      instance->frame.cnt = 0;
    } else {
      instance->frame.cnt += mult;
    }

    gen_data(&instance->frame, btn, (uint16_t)instance->frame.cnt);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->tx.is_running = true;
  } while (false);

  return ret;
}

/* ------------------------------------------------------------------------- */
/* Decoder                                                                    */
/* ------------------------------------------------------------------------- */

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;
  switch (instance->rx.parser_step) {
    case PRASTEL_RESET:
      // Lock on to any gap long enough to be a frame boundary. The remote leaves ~24 ms
      // between frames but only ~4.8 ms between its preamble and the first frame, so a
      // window centred on the 24 ms header drops that first frame of every burst.
      if ((!level) && (duration > TIMING.te_short * 12) && (duration < TIMING.te_short * 86)) {
        instance->rx.parser_step = PRASTEL_FOUND_START_BIT;
      }
      break;
    case PRASTEL_FOUND_START_BIT:
      if (!level) {
        break;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        instance->rx.parser_step = PRASTEL_SAVE_DURATION;
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
      } else {
        instance->rx.parser_step = PRASTEL_RESET;
      }
      break;
    case PRASTEL_SAVE_DURATION:
      if (!level) { // save interval
        if (duration >= (TIMING.te_short * 4)) {
          instance->rx.parser_step = PRASTEL_FOUND_START_BIT;
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;

            subghz_codec_emit(instance);
          }
          break;
        }
        instance->rx.te_last = duration;
        instance->rx.parser_step = PRASTEL_CHECK_DURATION;
      } else {
        instance->rx.parser_step = PRASTEL_RESET;
      }
      break;
    case PRASTEL_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = PRASTEL_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = PRASTEL_SAVE_DURATION;
        } else
          instance->rx.parser_step = PRASTEL_RESET;
      } else {
        instance->rx.parser_step = PRASTEL_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  remote_controller(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:%011llX\r\n"
                         "Sn:%08lX\r\n"
                         "Btn:%01X\r\n"
                         "Cnt:%04lX\r\n",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         instance->frame.data & 0x3FFFFFFFFFFULL,
                         instance->frame.serial,
                         instance->frame.btn,
                         instance->frame.cnt);
}

/* ------------------------------------------------------------------------- */
/* Key generation                                                             */
/* ------------------------------------------------------------------------- */

const subghz_codec_ops_t g_subghz_prastel = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
