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
// Upstream 4670a4cbe84a, lib/subghz/protocols/ditec_gol4.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_DITEC_GOL4";

#define DITEC_FRAME_BITS 54U

#define GOL4_RAW_BYTES 7

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 1100,
    .te_delta = 200,
    .frame_bits = DITEC_FRAME_BITS,
};

typedef enum {
  DITEC_GOL4_RESET = 0,
  DITEC_GOL4_START_BIT,
  DITEC_GOL4_SAVE_DURATION,
  DITEC_GOL4_CHECK_DURATION,
} subghz_ditec_gol4_decoder_step_t;

static uint8_t gol4_bit_reverse(uint8_t b) {
  b &= 0xFF;
  uint8_t result = 0;
  for (uint8_t i = 0; i < 8; i++) {
    result = (uint8_t)((result << 1) | (b & 1));
    b >>= 1;
  }
  return result;
}

static uint8_t gol4_bit_parity(uint8_t b) {
  uint8_t p = 0;
  for (uint8_t i = 0; i < 8; i++) {
    if ((b >> i) & 1u)
      p ^= 1u;
  }
  return p;
}

static uint8_t gol4_lcg_step(uint8_t seed, uint8_t steps) {
  uint8_t x = seed & 0xFF;
  steps &= 0xFF;
  for (uint8_t i = 0; i < steps; i++) {
    x = (uint8_t)((21 * x + 1) & 0xFF);
  }
  return x;
}

static uint8_t gol4_lcg_inverse(uint8_t target, uint8_t steps) {
  steps &= 0xFF;
  if (steps == 0)
    return target & 0xFF;
  return gol4_lcg_step(target, (uint8_t)(256 - steps));
}

static void gol4_decode_rotate_and_bitrev(uint8_t *raw) {
  uint8_t carry = 0;
  for (uint8_t r = 0; r < 3; r++) {
    for (uint8_t i = 2; i < 7; i++) {
      uint8_t new_carry = raw[i] & 1;
      raw[i] = (uint8_t)(((raw[i] >> 1) | (carry << 7)) & 0xFF);
      carry = new_carry;
    }
  }

  raw[0] = gol4_bit_reverse(raw[0]);
  raw[1] = gol4_bit_reverse(raw[1]);
  raw[3] = gol4_bit_reverse(raw[3]);
  raw[4] = gol4_bit_reverse(raw[4]);

  uint8_t b2 = raw[2] & 0xDF;
  b2 = (uint8_t)(((b2 << 4) | (b2 >> 4)) & 0xFF);
  b2 = (uint8_t)((~b2) & 0xFF);
  raw[2] = gol4_bit_reverse(b2);

  raw[5] = gol4_bit_reverse(raw[5]);
  raw[6] = gol4_bit_reverse(raw[6]);
}

static bool gol4_decode_lcg_xor(uint8_t *raw) {
  if (raw[6] & 0x80)
    raw[5] ^= 1;

  uint8_t out5 = gol4_lcg_inverse(raw[5], 0xFE);
  raw[5] = out5;

  uint8_t out6 = gol4_lcg_inverse(raw[6], raw[5]);
  raw[6] = out6;

  raw[5] ^= 0xA7;
  raw[6] ^= 0x69;
  return true;
}

static bool gol4_rolling_decode(uint8_t *raw) {
  gol4_decode_rotate_and_bitrev(raw);
  return gol4_decode_lcg_xor(raw);
}

static bool gol4_encode_lcg_xor(uint8_t *raw) {
  uint8_t dec5 = (uint8_t)(raw[5] ^ 0xA7);
  uint8_t dec6 = (uint8_t)(raw[6] ^ 0x69);

  uint8_t enc6 = gol4_lcg_step(dec6, dec5);
  uint8_t enc5 = gol4_lcg_step(dec5, 0xFE);

  if (enc6 & 0x80)
    enc5 ^= 1;

  raw[5] = enc5;
  raw[6] = enc6;
  return true;
}

static void gol4_encode_bitrev_and_rotate(uint8_t *raw) {
  raw[0] = gol4_bit_reverse(raw[0]);
  raw[1] = gol4_bit_reverse(raw[1]);
  raw[3] = gol4_bit_reverse(raw[3]);
  raw[4] = gol4_bit_reverse(raw[4]);

  if (raw[2] == 0x0) {
    raw[2] = 0xF0;
  }
  uint8_t b2 = gol4_bit_reverse(raw[2]);
  b2 = (uint8_t)(~b2);
  b2 = (uint8_t)(((b2 << 4) | (b2 >> 4)) & 0xFF);
  b2 &= 0xDF;
  raw[2] = b2;

  raw[5] = gol4_bit_reverse(raw[5]);
  raw[6] = gol4_bit_reverse(raw[6]);

  uint8_t p5 = gol4_bit_parity(raw[5]);
  uint8_t p6 = gol4_bit_parity(raw[6]);

  uint8_t carry = 0;
  for (uint8_t r = 0; r < 3; r++) {
    for (int8_t i = 6; i >= 2; i--) {
      uint8_t new_carry = (uint8_t)((raw[i] >> 7) & 1);
      raw[i] = (uint8_t)(((raw[i] << 1) | carry) & 0xFF);
      carry = new_carry;
    }
  }

  raw[6] = (p5 == p6) ? (uint8_t)(raw[6] & 0xFBu) : (uint8_t)(raw[6] | 0x04u);
}

static bool gol4_rolling_encode(uint8_t *raw) {
  if (!raw)
    return false;
  if (!gol4_encode_lcg_xor(raw))
    return false;
  gol4_encode_bitrev_and_rotate(raw);
  return true;
}

static void bits_to_raw(const uint8_t *bits, uint8_t *raw) {
  memset(raw, 0, GOL4_RAW_BYTES);
  for (uint8_t i = 0; i < TIMING.frame_bits; i++) {
    uint8_t byte_idx = i / 8;
    uint8_t bit_idx = 7 - (i % 8);
    if (bits[i])
      raw[byte_idx] |= (1 << bit_idx);
  }
}

static void raw_to_bits(const uint8_t *raw, uint8_t *bits) {
  for (uint8_t i = 0; i < TIMING.frame_bits; i++) {
    uint8_t byte_idx = i / 8;
    uint8_t bit_idx = 7 - (i % 8);
    bits[i] = (uint8_t)((raw[byte_idx] >> bit_idx) & 1);
  }
}

static uint64_t bits_to_data(const uint8_t *bits) {
  uint64_t data = 0;
  for (uint8_t i = 0; i < TIMING.frame_bits; i++) {
    data = (data << 1) | (uint64_t)(bits[i] & 1);
  }
  return data;
}

static uint32_t serial_to_display(const uint8_t *s) {
  if (!s)
    return 0;
  return (uint32_t)((s[0] << 24) | (s[4] << 16) | (s[1] << 8) | s[3]);
}

static void build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 22);
  // Start bit
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 2);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    }
  }

  instance->tx.size_upload = index;
  return;
}

static void decode_key(subghz_frame_t *instance) {
  // Ditec GOL4 Decoder
  // 2025 - 2026.02 - @xMasterX (MMX) & @zero-mega

  // RAW Samples
  // 0xCCB2F83208122 - btn 1 = 0011001100101100 101111 100000110010000 01000000100100010

  // Programming mode:
  // 0xCCB1F832103B9 - btn 0 = 0011001100101100 011111 100000110010000 10000001110111001
  // Regular buttons:
  // 0xCCB2F8320ED66 - btn 1 = 0011001100101100 101111 100000110010000 01110110101100110
  // 0xCCB37832104A6 - btn 2 = 0011001100101100 110111 100000110010000 10000010010100110
  // 0xCCB3B8320DB4E - btn 4 = 0011001100101100 111011 100000110010000 01101101101001110
  // 0xCCB3D8320E855 - btn 8 = 0011001100101100 111101 100000110010000 01110100001010101

  // Regular buttons:
  // Decoded array: CC 34 71 83 09 F8 C1
  // Decoded array: CC 34 71 83 09 F9 C1
  // Decoded array: CC 34 72 83 09 FA C1
  // Decoded array: CC 34 74 83 09 FB C1
  // Decoded array: CC 34 78 83 09 FC C1
  // Programming mode
  // Decoded array: CC 34 F0 83 09 FD C1
  // Decoded array: CC 34 F0 83 09 FE C1

  uint8_t bits[DITEC_FRAME_BITS];
  uint64_t data = instance->data;
  for (int i = TIMING.frame_bits - 1; i >= 0; i--) {
    bits[i] = (uint8_t)(data & 1);
    data >>= 1;
  }
  uint8_t decrypted[GOL4_RAW_BYTES];
  bits_to_raw(bits, decrypted);

  if (gol4_rolling_decode(decrypted)) {
    uint8_t temp_serial[5];
    memcpy(temp_serial, decrypted, 5);
    instance->serial = serial_to_display(temp_serial);
    instance->btn = decrypted[2] & 0x0F;
    instance->cnt = (uint16_t)((decrypted[5] | (decrypted[6] << 8)) & 0xFFFF);

    if (instance->saved_button == 0)
      instance->saved_button = instance->btn;
  }
}

static void encode_key(subghz_frame_t *instance) {
  // Encoder crypto part:

  uint8_t decrypted[GOL4_RAW_BYTES];
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;

  instance->btn = instance->saved_button;

  if ((instance->cnt + 1) > 0xFFFF) {
    instance->cnt = 0;
  } else {
    instance->cnt += 1;
  }

  decrypted[0] = (uint8_t)((instance->serial >> 24) & 0xFF);
  decrypted[4] = (uint8_t)((instance->serial >> 16) & 0xFF);
  decrypted[1] = (uint8_t)((instance->serial >> 8) & 0xFF);
  decrypted[3] = (uint8_t)(instance->serial & 0xFF);
  decrypted[2] = (uint8_t)(instance->btn & 0x0F);

  uint16_t counter = (uint16_t)(instance->cnt & 0xFFFF);
  decrypted[5] = (uint8_t)(counter & 0xFF);
  decrypted[6] = (uint8_t)((counter >> 8) & 0xFF);

  gol4_rolling_encode(decrypted);

  uint8_t bits[DITEC_FRAME_BITS];
  raw_to_bits(decrypted, bits);
  instance->data = bits_to_data(bits);
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    //  Optional parameter
    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    decode_key(&instance->frame);
    encode_key(&instance->frame);
    build_waveform(instance);

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.parser_step) {
    case DITEC_GOL4_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 22) < (TIMING.te_long * 4))) {
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = DITEC_GOL4_START_BIT;
      }
      break;

    case DITEC_GOL4_START_BIT:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short * 2) < TIMING.te_delta)) {
        instance->rx.parser_step = DITEC_GOL4_SAVE_DURATION;
      } else {
        instance->rx.parser_step = DITEC_GOL4_RESET;
      }
      break;

    case DITEC_GOL4_SAVE_DURATION:
      if (!level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = DITEC_GOL4_CHECK_DURATION;
      } else {
        instance->rx.parser_step = DITEC_GOL4_RESET;
      }
      break;

    case DITEC_GOL4_CHECK_DURATION:
      if (level) {
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = DITEC_GOL4_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = DITEC_GOL4_SAVE_DURATION;
        }
      } else {
        if (DURATION_DIFF(instance->rx.te_last, TIMING.te_long * 20) < (TIMING.te_long * 3)) {
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            // 54 bits received, save and continue
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = TIMING.frame_bits;

            subghz_codec_emit(instance);
          }
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = DITEC_GOL4_RESET;
        } else {
          instance->rx.parser_step = DITEC_GOL4_RESET;
        }
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  decode_key(&instance->frame);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key:0x%0lX%08lX\r\n"
                         "Serial:0x%08lX\r\n"
                         "Btn:%01X %s\r\n"
                         "Cnt:%04lX",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint32_t)(instance->frame.data >> 32),
                         (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                         instance->frame.serial,
                         instance->frame.btn,
                         (instance->frame.btn == 0x0) ? "- Prog" : "",
                         instance->frame.cnt);
}

const subghz_codec_ops_t g_subghz_ditec_gol4 = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 4,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
