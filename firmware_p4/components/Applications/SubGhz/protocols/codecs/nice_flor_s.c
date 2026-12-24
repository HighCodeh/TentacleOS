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
// Upstream 4670a4cbe84a, lib/subghz/protocols/nice_flor_s.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"
#include "tos_storage_paths.h"

#define TABLE_PATH TOS_PATH_SUBGHZ_ASSETS "/nice_flor_s"

static const char *TAG __attribute__((unused)) = "SUBGHZ_NICE_FLOR_S";

#define SUBGHZ_NO_NICE_FLOR_S_RAINBOW_TABLE 0
#define SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME    "Nice FloR-S"
static const uint8_t *table(const char *file_name);

#define SUBGHZ_NICE_FLOR_S_RAINBOW_TABLE_SIZE_BYTES 32

/*
 * https://phreakerclub.com/1615
 * https://phreakerclub.com/forum/showthread.php?t=2360
 * https://vrtp.ru/index.php?showtopic=27867
 */

static uint8_t s_nice_flors_counter_mode = 0;

#define NICE_ONE_COUNT_BIT        72
#define NICE_ONE_NAME             "Nice One"
#define NICE_O_NAME               "Nice O-Code"
#define NICE_O_LONG_COUNT_BIT     112
#define NICE_FLOR_S_IC_PLAIN      0xFFFFu
#define NICE_O_FRESH_REPORTS      1u
#define NICE_O_MIN_SAMPLES        4
#define NICE_O_MAX_SAMPLES        16
#define NICE_FLOR_S_CREATE_PARCEL 0x3
#define NICE_O_CERT_SENDS         20
#define NICE_O_CERT_PARCELS       16
#define NICE_O_RELEASE_PARCELS    2

static const subghz_timing_t TIMING = {
    .te_short = 500,
    .te_long = 1000,
    .te_delta = 300,
    .frame_bits = 52,
};

typedef struct {
  subghz_codec_state_t state;
  const char *nice_flor_s_rainbow_table_file_name;

  uint16_t ic;
  uint8_t held_count_bit;
  bool o_code : 1;
  bool o_code_no_ic : 1;
  bool skip_o_code : 1;
  bool held_repeat : 1;
  bool has_held : 1;
  uint8_t fresh_run : 2;
  uint8_t cert_cnt;
  uint32_t cert;

  uint32_t held_lo;
  uint32_t held_hi;
  uint32_t held_trail;
} subghz_nice_flor_s_rx_t;

typedef struct {
  subghz_codec_state_t state;
  const char *nice_flor_s_rainbow_table_file_name;

  uint32_t cert;
  uint16_t ic;
  bool o_code;
  bool cert_on;
} subghz_nice_flor_s_tx_t;

typedef enum {
  NICE_FLOR_S_RESET = 0,
  NICE_FLOR_S_CHECK_HEADER,
  NICE_FLOR_S_FOUND_HEADER,
  NICE_FLOR_S_SAVE_DURATION,
  NICE_FLOR_S_CHECK_DURATION,
} subghz_nice_flor_s_decoder_step_t;

/* counter is scrambled on air; encode and decode are different maps */
#define NICE_O_CNT_C 0x8B89u

static void
remote_controller(subghz_frame_t *instance, const char *file_name, uint16_t ic, bool o_code);

static uint64_t nice_o_make_key(
    uint32_t serial, uint16_t cnt, uint8_t btn, uint8_t parcel, uint16_t ic, const char *file_name);

static uint64_t encrypt(uint64_t data, const char *file_name);

static void nice_o_cert_data(uint8_t *p, uint8_t index, uint32_t cert, uint64_t body);

static void nice_one_get_data(uint8_t *p, uint8_t num_parcel, uint8_t flags);

static uint16_t nice_o_cnt_g(uint16_t c) {
  uint16_t b = c & 0x2222;
  return (uint16_t)(c ^ (b >> 1) ^ (b << 1));
}

static uint16_t nice_o_cnt_swap(uint16_t cnt) {
  return (uint16_t)(nice_o_cnt_g(cnt) ^ NICE_O_CNT_C);
}

static uint16_t nice_o_cnt_enc(uint16_t cnt) {
  return nice_o_cnt_g((uint16_t)(cnt ^ NICE_O_CNT_C));
}

static void build_waveform(subghz_nice_flor_s_tx_t *instance, uint8_t btn, const char *file_name) {
  size_t index = 0;
  btn = instance->state.frame.btn;

  if (instance->state.frame.saved_button == 0)
    instance->state.frame.saved_button = btn;

  btn = instance->state.frame.saved_button;

  const bool cnt_literal = instance->o_code && s_nice_flors_counter_mode != 0;
  if (cnt_literal)
    instance->state.frame.cnt = nice_o_cnt_enc(instance->state.frame.cnt);

  if (s_nice_flors_counter_mode == 0) {
    if ((instance->state.frame.cnt + 1) > 0xFFFF) {
      instance->state.frame.cnt = 0;
    } else {
      instance->state.frame.cnt += 1;
    }
  } else if (s_nice_flors_counter_mode == 1) {
    // Mode 1 (floxi2r)
    // 0001 / FFFE
    if (instance->state.frame.cnt == 0xFFFE) {
      instance->state.frame.cnt = 0x0001;
    } else {
      instance->state.frame.cnt = 0xFFFE;
    }
  } else {
    // Mode 2 (ox2)
    // 0x0000 / 0x0001
    if (instance->state.frame.cnt >= 0x0001) {
      instance->state.frame.cnt = 0;
    } else {
      instance->state.frame.cnt++;
    }
  }

  if (cnt_literal)
    instance->state.frame.cnt = nice_o_cnt_swap(instance->state.frame.cnt);

  const bool o_code = instance->o_code;
  uint64_t decrypt = ((uint64_t)instance->state.frame.serial << 16) | instance->state.frame.cnt;
  uint64_t enc_part = encrypt(decrypt, file_name);

  const uint8_t parcels = instance->cert_on ? NICE_O_CERT_PARCELS : 16;

  for (int i = 0; i < parcels; i++) {
    static const uint64_t loops[16] = {
        0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0x7, 0x8, 0x9, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF};

    if (o_code) {
      instance->state.frame.data = nice_o_make_key(instance->state.frame.serial,
                                                   instance->state.frame.cnt,
                                                   btn,
                                                   (uint8_t)loops[i],
                                                   instance->ic,
                                                   file_name);
    } else {
      uint8_t byte = btn << 4 | (0xF ^ btn ^ loops[i]);
      instance->state.frame.data = (uint64_t)byte << 44 | enc_part;
    }

    instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 37);

    instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);
    instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);

    for (uint8_t j = 52; j > 0; j--) {
      if (SUBGHZ_BIT(instance->state.frame.data, j - 1)) {
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
        instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
      } else {
        instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
        instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
      }
    }
    if (instance->state.frame.data_count_bit == NICE_ONE_COUNT_BIT) {
      uint8_t add_data[15] = {0};
      for (size_t i = 0; i < 7; i++) {
        add_data[i] = (instance->state.frame.data >> (48 - i * 8)) & 0xFF;
      }
      uint8_t flags = 0;
      if (o_code) {
        flags = 0x4;
        if (i + NICE_O_RELEASE_PARCELS >= parcels)
          flags |= 0x1;
      } else if (loops[i]) {
        flags = 0x1;
      }
      if (instance->cert_on)
        flags |= 0x2;
      nice_one_get_data(add_data, loops[i], flags);
      const size_t tail = instance->cert_on ? 8 : 3;
      if (instance->cert_on) {
        nice_o_cert_data(add_data,
                         (uint8_t)(((loops[i] + 1) ^ instance->state.frame.cnt) & 0x0F),
                         instance->cert ^ (instance->state.frame.serial & 0xFFFFFF),
                         instance->state.frame.data);
      }
      instance->state.frame.data_2 = 0;
      for (size_t j = 7; j < 7 + tail; j++) {
        instance->state.frame.data_2 <<= 8;
        instance->state.frame.data_2 += add_data[j];
      }

      for (uint8_t j = (uint8_t)(tail * 8); j > 4; j--) {
        if (SUBGHZ_BIT(instance->state.frame.data_2, j - 1)) {
          instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
          instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
        } else {
          instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
          instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
        }
      }
    }

    instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);
  }
  instance->state.tx.size_upload = index;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_nice_flor_s_tx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);
    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_nice_flors_counter_mode = (uint8_t)tmp_counter_mode;
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t ic_data[2] = {0xFF, 0xFF};
    if (subghz_fields_read_hex(fields, "IC", ic_data, sizeof(ic_data))) {
      instance->ic = (uint16_t)ic_data[0] << 8 | ic_data[1];
      instance->o_code = true;
    } else {
      instance->ic = NICE_FLOR_S_IC_PLAIN;
      instance->o_code = false;
    }

    instance->cert = 0;
    instance->cert_on = false;
    uint32_t cert_cnt = 0;
    if (instance->o_code && subghz_fields_rewind(fields)) {
      uint8_t cert_data[3] = {0};
      if (subghz_fields_read_hex(fields, "Cert", cert_data, sizeof(cert_data))) {
        instance->cert = (uint32_t)cert_data[0] << 16 | (uint32_t)cert_data[1] << 8 | cert_data[2];
      }
      if (subghz_fields_rewind(fields)) {
        subghz_fields_read_uint32(fields, "Cert_Cnt", &cert_cnt, 1);
      }
      instance->cert_on = instance->cert && (cert_cnt < NICE_O_CERT_SENDS) &&
                          (instance->state.frame.data_count_bit == NICE_ONE_COUNT_BIT);
    }

    remote_controller(&instance->state.frame,
                      instance->nice_flor_s_rainbow_table_file_name,
                      instance->ic,
                      instance->o_code);
    build_waveform(
        instance, instance->state.frame.btn, instance->nice_flor_s_rainbow_table_file_name);

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    if (instance->cert_on) {
      cert_cnt++;
      if (subghz_fields_rewind(fields))
        (void)subghz_fields_update_uint32(fields, "Cert_Cnt", &cert_cnt, 1);
    } else if (instance->state.frame.data_count_bit == NICE_ONE_COUNT_BIT) {
      if (!subghz_fields_rewind(fields)) {
        break;
      }
      uint32_t temp = (instance->state.frame.data_2 >> 4) & 0xFFFFF;
      (void)subghz_fields_update_uint32(fields, "Data", &temp, 1);
    }

    instance->state.tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

static uint32_t nice_one_crc(uint8_t *p, uint8_t start, uint8_t end) {
  uint8_t crc = 0;
  uint8_t crc_data = 0xff;
  for (uint8_t i = start; i < end; i++) {
    if (subghz_bits_get_bit_array(p, i)) {
      crc = crc_data ^ 1;
    } else {
      crc = crc_data;
    }
    crc_data >>= 1;
    if ((crc & 0x01)) {
      crc_data ^= 0x97;
    }
  }
  crc = 0;
  for (uint8_t i = 0; i < 8; i++) {
    crc <<= 1;
    if ((crc_data >> i) & 0x01)
      crc = crc | 1;
  }
  return crc;
}

/* O-Code k table; differs from the Nice One formula at parcels 8..B */
static const uint8_t nice_o_k[16] = {
    0x8F, 0x8E, 0x8D, 0x8C, 0x84, 0x85, 0x86, 0x87, 0x8F, 0x8C, 0x89, 0x8D, 0x8C, 0x8D, 0x8E, 0x8F};

/* flags: bit 0 release, bit 1 certificate frame, bit 2 O-Code table */
static void nice_one_get_data(uint8_t *p, uint8_t num_parcel, uint8_t flags) {
  uint8_t k = 0;
  uint8_t crc = 0;
  num_parcel &= 0x0F;
  p[1] = (p[1] & 0x0f) | ((0x0f ^ (p[0] & 0x0F) ^ num_parcel) << 4);
  if (flags & 0x4) {
    k = nice_o_k[num_parcel];
  } else {
    k = num_parcel ^ (num_parcel < 4 ? 0x8f : 0x80);
  }
  if (flags & 0x2)
    k |= 0x40;
  p[7] = k;
  p[8] = (uint8_t)(((flags & 0x3) ^ k) << 4);

  crc = nice_one_crc(p, 4, 68);

  p[8] |= crc >> 4;
  p[9] = crc << 4;
}

/* certificate tail: 0xE marker, 4 bit index, masked certificate, CRC */
static void nice_o_cert_data(uint8_t *p, uint8_t index, uint32_t cert, uint64_t body) {
  const uint32_t v = (cert ^ (uint32_t)body) & 0xFFFFFF;
  p[9] |= 0x0E;
  p[10] = (uint8_t)(index << 4) | (uint8_t)(v >> 20);
  p[11] = (uint8_t)(v >> 12);
  p[12] = (uint8_t)(v >> 4);
  p[13] = (uint8_t)(v << 4);
  const uint8_t crc = (uint8_t)nice_one_crc(p, 68, 108);
  p[13] |= crc >> 4;
  p[14] = (uint8_t)(crc << 4);
}

static uint8_t get_byte_from_buffer(const uint8_t *buffer, uint8_t address) {
  return buffer[address];
}

static inline void rx_magic_xor(uint8_t *p, uint8_t k) {
  for (uint8_t i = 1; i < 6; i++) {
    p[i] ^= k;
  }
}

static uint64_t encrypt_ic(uint64_t data, uint16_t ic, const char *file_name) {
  const uint8_t *buffer_ptr = table(file_name);
  if (!buffer_ptr)
    return SUBGHZ_NO_NICE_FLOR_S_RAINBOW_TABLE;

  uint8_t *p = (uint8_t *)&data;

  uint8_t k = 0;
  for (uint8_t y = 0; y < 2; y++) {
    k = get_byte_from_buffer(buffer_ptr, p[0] & 0x1f);
    rx_magic_xor(p, k);

    p[5] &= 0x0f;
    p[0] ^= k & 0xe0;
    k = get_byte_from_buffer(buffer_ptr, p[0] >> 3) + 0x25;
    rx_magic_xor(p, k);

    p[5] &= 0x0f;
    p[0] ^= k & 0x7;
    if (y == 0) {
      k = p[0];
      p[0] = p[1];
      p[1] = k;
    }
  }

  p[5] = ~p[5] & 0x0f;
  k = ~p[4];
  p[4] = p[0] ^ (uint8_t)(ic >> 8);
  p[0] = ~p[2];
  p[2] = k;
  k = p[1] ^ (uint8_t)ic;
  p[1] = ~p[3];
  p[3] = k;

  return data;
}

static uint64_t encrypt(uint64_t data, const char *file_name) {
  return encrypt_ic(data, NICE_FLOR_S_IC_PLAIN, file_name);
}

static uint64_t decrypt_ic_buffer(uint64_t data, uint16_t ic, const uint8_t *buffer_ptr) {
  uint8_t *p = (uint8_t *)&data;

  uint8_t k = 0;

  k = p[4] ^ (uint8_t)(ic >> 8);
  p[5] = ~p[5];
  p[4] = ~p[2];
  p[2] = ~p[0];
  p[0] = k;
  k = p[3] ^ (uint8_t)ic;
  p[3] = ~p[1];
  p[1] = k;

  for (uint8_t y = 0; y < 2; y++) {
    k = get_byte_from_buffer(buffer_ptr, p[0] >> 3) + 0x25;
    rx_magic_xor(p, k);

    p[5] &= 0x0f;
    p[0] ^= k & 0x7;
    k = get_byte_from_buffer(buffer_ptr, p[0] & 0x1f);
    rx_magic_xor(p, k);

    p[5] &= 0x0f;
    p[0] ^= k & 0xe0;

    if (y == 0) {
      k = p[0];
      p[0] = p[1];
      p[1] = k;
    }
  }

  return data;
}

static uint8_t s_nice_flor_s_table[SUBGHZ_NICE_FLOR_S_RAINBOW_TABLE_SIZE_BYTES];
static char s_nice_flor_s_table_path[64];
static bool s_nice_flor_s_table_valid = false;

static const uint8_t *table(const char *file_name) {
  if (!file_name)
    return NULL;
  if (s_nice_flor_s_table_valid && (strcmp(s_nice_flor_s_table_path, file_name) == 0)) {
    return s_nice_flor_s_table;
  }

  s_nice_flor_s_table_valid = false;
  if (!subghz_keys_raw_get_data(
          file_name, 0, s_nice_flor_s_table, SUBGHZ_NICE_FLOR_S_RAINBOW_TABLE_SIZE_BYTES)) {
    return NULL;
  }
  if (strlen(file_name) < sizeof(s_nice_flor_s_table_path)) {
    strcpy(s_nice_flor_s_table_path, file_name);
    s_nice_flor_s_table_valid = true;
  }
  return s_nice_flor_s_table;
}

static uint64_t decrypt_ic(uint64_t data, uint16_t ic, const char *file_name) {
  const uint8_t *buffer = table(file_name);
  if (!buffer)
    return SUBGHZ_NO_NICE_FLOR_S_RAINBOW_TABLE;
  return decrypt_ic_buffer(data, ic, buffer);
}

static uint64_t decrypt_frame(subghz_frame_t *instance, const char *file_name) {
  return decrypt_ic(instance->data, NICE_FLOR_S_IC_PLAIN, file_name);
}

static void nice_o_mask(uint8_t n, uint32_t *mask_32, uint16_t *mask_16) {
  const uint32_t a = (uint32_t)(0x0Eu - n) & 0x0Fu;
  const uint32_t b = (uint32_t)(n + 2u);
  const uint32_t odd = (uint32_t)n & 1u;
  const uint32_t c = b + (odd << 1);
  const uint32_t bn = b & 0x0Fu;
  const uint32_t cn = c & 0x0Fu;

  uint32_t m = (a << 8) | (bn << 4) | (bn << 20) | (a << 24) | cn | (cn << 16);
  m |= (((((b ^ (uint32_t)(0x0Eu - n) ^ c) & 0x0Fu) + (odd << 2)) << 12) & 0xFFFFu);

  if (mask_32)
    *mask_32 = m & 0x0FFFFFFFu;
  // REV16: swap the two bytes inside each halfword, then keep the low halfword
  if (mask_16)
    *mask_16 = (uint16_t)(((m & 0x00FFu) << 8) | ((m >> 8) & 0x00FFu));
}

static uint8_t nice_o_get_parcel(uint64_t data) {
  /* P0, the button, is bits 48..51 and P1 is bits 44..47, where P1 = 0xF ^ P0 ^ n.
   * Everything below bit 44 is ciphertext. */
  return (uint8_t)((((data >> 48) & 0x0Fu) ^ ((data >> 44) & 0x0Fu)) ^ 0x0Fu);
}

static bool nice_o_decrypt(uint64_t data,
                           uint16_t ic,
                           const char *file_name,
                           uint32_t *serial,
                           uint16_t *cnt,
                           uint8_t *btn) {
  uint32_t mask_32 = 0;
  uint16_t mask_16 = 0;
  nice_o_mask(nice_o_get_parcel(data), &mask_32, &mask_16);

  uint64_t decrypted = decrypt_ic(data, (uint16_t)(ic ^ mask_16), file_name);
  if (decrypted == SUBGHZ_NO_NICE_FLOR_S_RAINBOW_TABLE)
    return false;

  if (cnt)
    *cnt = nice_o_cnt_swap((uint16_t)decrypted);
  if (serial)
    *serial = (uint32_t)((decrypted >> 16) ^ mask_32) & 0x0FFFFFFFu;
  if (btn)
    *btn = (uint8_t)((data >> 48) & 0x0Fu);
  return true;
}

static uint64_t nice_o_make_key(uint32_t serial,
                                uint16_t cnt,
                                uint8_t btn,
                                uint8_t parcel,
                                uint16_t ic,
                                const char *file_name) {
  parcel &= 0x0Fu;
  uint32_t mask_32 = 0;
  uint16_t mask_16 = 0;
  nice_o_mask(parcel, &mask_32, &mask_16);

  const uint64_t plain = ((uint64_t)((serial ^ mask_32) & 0x0FFFFFFFu) << 16) | nice_o_cnt_enc(cnt);
  const uint64_t enc_part = encrypt_ic(plain, (uint16_t)(ic ^ mask_16), file_name);
  if (enc_part == SUBGHZ_NO_NICE_FLOR_S_RAINBOW_TABLE)
    return 0;

  const uint8_t byte = (uint8_t)((btn & 0x0Fu) << 4 | (0x0Fu ^ (btn & 0x0Fu) ^ parcel));
  return (uint64_t)byte << 44 | enc_part;
}

static void reset(void *context) {
  subghz_nice_flor_s_rx_t *instance = context;
  instance->ic = NICE_FLOR_S_IC_PLAIN;
  instance->cert = 0;
  instance->cert_cnt = 0;
  instance->o_code = false;
  instance->o_code_no_ic = false;
  instance->state.rx.parser_step = 0;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_nice_flor_s_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case NICE_FLOR_S_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 38) < TIMING.te_delta * 38)) {
        // Found start header Nice Flor-S
        instance->state.rx.parser_step = NICE_FLOR_S_CHECK_HEADER;
      }
      break;
    case NICE_FLOR_S_CHECK_HEADER:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta * 3)) {
        // Found next header Nice Flor-S
        instance->state.rx.parser_step = NICE_FLOR_S_FOUND_HEADER;
      } else {
        instance->state.rx.parser_step = NICE_FLOR_S_RESET;
      }
      break;
    case NICE_FLOR_S_FOUND_HEADER:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta * 3)) {
        // Found header Nice Flor-S
        instance->state.rx.parser_step = NICE_FLOR_S_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
      } else {
        instance->state.rx.parser_step = NICE_FLOR_S_RESET;
      }
      break;
    case NICE_FLOR_S_SAVE_DURATION:
      if (level) {
        if (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta) {
          // Found STOP bit
          instance->state.rx.parser_step = NICE_FLOR_S_RESET;
          if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) ||
              (instance->state.rx.decode_count_bit == NICE_ONE_COUNT_BIT) ||
              (instance->state.rx.decode_count_bit == NICE_O_LONG_COUNT_BIT)) {
            instance->state.frame.data = instance->state.frame.data_2;
            instance->state.frame.data_2 = instance->state.rx.decode_data;
            instance->state.rx.decode_data = instance->state.frame.data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            const bool long_o = (instance->state.frame.data_count_bit == NICE_O_LONG_COUNT_BIT);
            if (long_o) {
              instance->fresh_run = NICE_O_FRESH_REPORTS;
              instance->o_code = true;
              instance->o_code_no_ic = (instance->ic == NICE_FLOR_S_IC_PLAIN);
              subghz_codec_emit(&instance->state);
              break;
            }

            const uint32_t body = (uint32_t)instance->state.frame.data;

            if (instance->has_held && !instance->held_repeat) {
              const bool fresh = (instance->held_lo != body);
              const bool is_o = fresh && (instance->fresh_run >= NICE_O_FRESH_REPORTS);

              if (!fresh) {
                instance->fresh_run = 0;
              } else if (instance->fresh_run < NICE_O_FRESH_REPORTS) {
                instance->fresh_run++;
              }

              if (!fresh || is_o) {
                const uint64_t data = instance->state.frame.data;
                const uint64_t data_2 = instance->state.frame.data_2;
                const uint16_t count_bit = instance->state.frame.data_count_bit;
                instance->state.frame.data = (uint64_t)instance->held_hi << 32 | instance->held_lo;
                instance->state.frame.data_2 = instance->held_trail;
                instance->state.frame.data_count_bit = instance->held_count_bit;
                instance->o_code = is_o;
                instance->o_code_no_ic = is_o && (instance->ic == NICE_FLOR_S_IC_PLAIN);
                subghz_codec_emit(&instance->state);
                instance->state.frame.data = data;
                instance->state.frame.data_2 = data_2;
                instance->state.frame.data_count_bit = count_bit;
              }
            } else if (instance->has_held) {
              instance->fresh_run = 0;
            }
            instance->held_repeat = instance->has_held && (instance->held_lo == body);
            instance->held_lo = body;
            instance->held_hi = (uint32_t)(instance->state.frame.data >> 32);
            instance->held_trail = (uint32_t)instance->state.frame.data_2;
            instance->held_count_bit = (uint8_t)instance->state.frame.data_count_bit;
            instance->has_held = true;
          }
          break;
        } else {
          // save interval
          instance->state.rx.te_last = duration;
          instance->state.rx.parser_step = NICE_FLOR_S_CHECK_DURATION;
        }
      }
      break;
    case NICE_FLOR_S_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = NICE_FLOR_S_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = NICE_FLOR_S_SAVE_DURATION;
        } else
          instance->state.rx.parser_step = NICE_FLOR_S_RESET;
      } else {
        instance->state.rx.parser_step = NICE_FLOR_S_RESET;
      }
      if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
        instance->state.frame.data_2 = instance->state.rx.decode_data;
        instance->state.rx.decode_data = 0;
      }
      break;
  }
}

static void
remote_controller(subghz_frame_t *instance, const char *file_name, uint16_t ic, bool o_code) {
  /*
   * Protocol Nice Flor-S
   * Packet format Nice Flor-s: START-P0-P1-P2-P3-P4-P5-P6-P7-STOP
   * P0 (4-bit)    - button positional code - 1:0x1, 2:0x2, 3:0x4, 4:0x8;
   * P1 (4-bit)    - batch repetition number, calculated by the formula:
   * P1 = 0xF ^ P0 ^ n; where n changes from 1 to 15, then 0, and then in a circle
   * key 1: {0xE,0xF,0xC,0xD,0xA,0xB,0x8,0x9,0x6,0x7,0x4,0x5,0x2,0x3,0x0,0x1};
   * key 2: {0xD,0xC,0xF,0xE,0x9,0x8,0xB,0xA,0x5,0x4,0x7,0x6,0x1,0x0,0x3,0x2};
   * key 3: {0xB,0xA,0x9,0x8,0xF,0xE,0xD,0xC,0x3,0x2,0x1,0x0,0x7,0x6,0x5,0x4};
   * key 4: {0x7,0x6,0x5,0x4,0x3,0x2,0x1,0x0,0xF,0xE,0xD,0xC,0xB,0xA,0x9,0x8};
   * P2 (4-bit)    - part of the serial number, P2 = (K ^ S3) & 0xF;
   * P3 (byte)     - the major part of the encrypted index
   * P4 (byte)     - the low-order part of the encrypted index
   * P5 (byte)     - part of the serial number, P5 = K ^ S2;
   * P6 (byte)     - part of the serial number, P6 = K ^ S1;
   * P7 (byte)     - part of the serial number, P7 = K ^ S0;
   * K (byte)      - depends on P3 and P4, K = Fk(P3, P4);
   * S3,S2,S1,S0   - serial number of the console 28 bit.
   *
   * data    => 0x1c5783607f7b3     key  serial  cnt
   * decrypt => 0x10436c6820444 => 0x1  0436c682 0444
   *
   * Protocol Nice One
   * Generally repeats the Nice Flor-S protocol, but there are a few changes
   * Packet format first 52 bytes repeat Nice Flor-S protocol
   * The additional 20 bytes contain the code of the pressed button,
   *    the button hold bit and the CRC of the entire message.
   *       START-P0-P1-P2-P3-P4-P5-P6-P7-P8-P9-P10-STOP
   * P7 (byte)     - if (n<4) k=0x8f : k=0x80; P7= k^n;
   * P8 (byte)     - if (hold bit) b=0x00 : b=0x10; P8= b^(k<<4) | 4 hi bit crc
   * P10 (4-bit)   - 4 lo bit crc
   *                            key+b crc
   * data    => 0x1724A7D9A522F  899  D6 hold bit = 0 - just pressed the button
   * data    => 0x1424A7D9A522F  8AB  03 hold bit = 1 - button hold
   *
   * A small button hold counter (0..15) is stored between each press,
   *  i.e. if 1 press of the button stops counter 6, then the next press
   *  of the button will start from the value 7 (hold bit = 0), 8 (hold bit = 1)...
   *  further up to 15 with overflow
   *
   */
  if (!file_name) {
    instance->cnt = 0;
    instance->serial = 0;
    instance->btn = 0;
  } else if (o_code) {
    uint32_t serial = 0;
    uint16_t cnt = 0;
    uint8_t btn = 0;
    if (nice_o_decrypt(instance->data, ic, file_name, &serial, &cnt, &btn)) {
      instance->serial = serial;
      instance->cnt = cnt;
      instance->btn = btn;
    } else {
      instance->cnt = 0;
      instance->serial = 0;
      instance->btn = 0;
    }
  } else {
    uint64_t decrypt = decrypt_frame(instance, file_name);
    instance->cnt = decrypt & 0xFFFF;
    instance->serial = (decrypt >> 16) & 0xFFFFFFF;
    instance->btn = (decrypt >> 48) & 0xF;
  }
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static uint32_t frame_cert(subghz_frame_t *generic) {
  return (uint32_t)((generic->data_2 >> 8) ^ generic->data ^ generic->serial) & 0xFFFFFF;
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_nice_flor_s_rx_t *instance = context;
  subghz_frame_t *frame = &instance->state.frame;
  esp_err_t ret = subghz_frame_write(frame, fields);
  if (ret != ESP_OK)
    return ret;
  if (frame->data_count_bit == NICE_ONE_COUNT_BIT) {
    uint32_t data = (uint32_t)frame->data_2;
    if (!subghz_fields_write_uint32(fields, "Data", &data, 1))
      return ESP_ERR_INVALID_SIZE;
  }
  if (instance->o_code) {
    bool ok = subghz_fields_rewind(fields);
    if (ok && instance->o_code_no_ic) {
      uint32_t no_ic = 1;
      ok = subghz_fields_update_uint32(fields, "No_IC", &no_ic, 1);
    } else if (ok) {
      uint8_t ic_data[2] = {(uint8_t)(instance->ic >> 8), (uint8_t)instance->ic};
      ok = subghz_fields_update_hex(fields, "IC", ic_data, sizeof(ic_data));
    }
    if (!ok) {
      ret = ESP_ERR_INVALID_ARG;
    }
  }
  if (instance->state.frame.data_count_bit == NICE_O_LONG_COUNT_BIT) {
    uint8_t d2[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      d2[sizeof(uint64_t) - i - 1] = (instance->state.frame.data_2 >> i * 8) & 0xFF;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
    }
    if ((ret == ESP_OK) && !subghz_fields_update_hex(fields, "Data2", d2, sizeof(d2))) {
      ret = ESP_ERR_INVALID_ARG;
    }
    if ((ret == ESP_OK) && !instance->o_code_no_ic) {
      remote_controller(&instance->state.frame,
                        instance->nice_flor_s_rainbow_table_file_name,
                        instance->ic,
                        instance->o_code);
      const uint32_t cert = frame_cert(&instance->state.frame);
      uint8_t cert_data[3] = {(uint8_t)(cert >> 16), (uint8_t)(cert >> 8), (uint8_t)cert};
      if (!subghz_fields_rewind(fields) ||
          !subghz_fields_update_hex(fields, "Cert", cert_data, sizeof(cert_data))) {
        ret = ESP_ERR_INVALID_ARG;
      }
    }
  }
  return ret;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_nice_flor_s_rx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->state.frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if ((instance->state.frame.data_count_bit != TIMING.frame_bits) &&
        (instance->state.frame.data_count_bit != NICE_ONE_COUNT_BIT) &&
        (instance->state.frame.data_count_bit != NICE_O_LONG_COUNT_BIT)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (instance->state.frame.data_count_bit == NICE_ONE_COUNT_BIT) {
      if (!subghz_fields_rewind(fields)) {
        ret = ESP_ERR_INVALID_ARG;
        break;
      }
      uint32_t temp = 0;
      if (!subghz_fields_read_uint32(fields, "Data", (uint32_t *)&temp, 1)) {
        ret = ESP_ERR_INVALID_ARG;
        break;
      }
      instance->state.frame.data_2 = (uint64_t)temp;
    } else if (instance->state.frame.data_count_bit == NICE_O_LONG_COUNT_BIT) {
      if (!subghz_fields_rewind(fields)) {
        ret = ESP_ERR_INVALID_ARG;
        break;
      }
      uint8_t d2[sizeof(uint64_t)] = {0};
      if (!subghz_fields_read_hex(fields, "Data2", d2, sizeof(d2))) {
        ret = ESP_ERR_INVALID_ARG;
        break;
      }
      instance->state.frame.data_2 = 0;
      for (size_t i = 0; i < sizeof(uint64_t); i++) {
        instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | d2[i];
      }
    }
    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_nice_flors_counter_mode = (uint8_t)tmp_counter_mode;
    }

    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t ic_data[2] = {0xFF, 0xFF};
    if (subghz_fields_read_hex(fields, "IC", ic_data, sizeof(ic_data))) {
      instance->ic = (uint16_t)ic_data[0] << 8 | ic_data[1];
      instance->o_code = true;
    } else {
      instance->ic = NICE_FLOR_S_IC_PLAIN;
      instance->o_code = false;
    }
    instance->cert = 0;
    instance->cert_cnt = 0;
    if (instance->o_code && subghz_fields_rewind(fields)) {
      uint8_t cert_data[3] = {0};
      if (subghz_fields_read_hex(fields, "Cert", cert_data, sizeof(cert_data))) {
        instance->cert = (uint32_t)cert_data[0] << 16 | (uint32_t)cert_data[1] << 8 | cert_data[2];
      }
      uint32_t used = 0;
      if (subghz_fields_rewind(fields) && subghz_fields_read_uint32(fields, "Cert_Cnt", &used, 1)) {
        instance->cert_cnt = (used > 0xFF) ? 0xFF : (uint8_t)used;
      }
    }

    uint32_t no_ic = 0;
    if (subghz_fields_rewind(fields) && subghz_fields_read_uint32(fields, "No_IC", &no_ic, 1) &&
        no_ic) {
      instance->ic = NICE_FLOR_S_IC_PLAIN;
      instance->o_code = true;
      instance->o_code_no_ic = true;
    } else {
      instance->o_code_no_ic = false;
    }
    instance->has_held = false;
    instance->held_repeat = false;
    instance->fresh_run = 0;
  } while (false);
  return ret;
}

static const char *get_variant_name(uint16_t bits, bool o_code) {
  if (o_code) {
    return NICE_O_NAME;
  }
  return (bits == NICE_ONE_COUNT_BIT) ? NICE_ONE_NAME : SUBGHZ_PROTOCOL_NICE_FLOR_S_NAME;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_nice_flor_s_rx_t *instance = context;

  remote_controller(&instance->state.frame,
                    instance->nice_flor_s_rainbow_table_file_name,
                    instance->ic,
                    instance->o_code);

  if (instance->o_code_no_ic) {
    subghz_text_cat_printf(output,
                           "%s %db\r\n"
                           "Key:%013llX\r\n"
                           "No installer code\r\n"
                           "Use Nice O-Code app\r\n"
                           "to receive and decode",
                           get_variant_name(instance->state.frame.data_count_bit, instance->o_code),
                           instance->state.frame.data_count_bit,
                           instance->state.frame.data);
  } else if (instance->o_code) {
    subghz_text_cat_printf(output,
                           "%s %db\r\n",
                           get_variant_name(instance->state.frame.data_count_bit, instance->o_code),
                           instance->state.frame.data_count_bit);
    if (instance->state.frame.data_count_bit == NICE_ONE_COUNT_BIT) {
      subghz_text_cat_printf(
          output, "Key:%013llX%llX\r\n", instance->state.frame.data, instance->state.frame.data_2);
    } else {
      subghz_text_cat_printf(output, "Key:%013llX\r\n", instance->state.frame.data);
    }
    subghz_text_cat_printf(output,
                           "Sn:%05lX IC:%04X\r\n"
                           "Cnt:%04lX Btn:%02X\r\n",
                           instance->state.frame.serial,
                           instance->ic,
                           instance->state.frame.cnt,
                           instance->state.frame.btn);
    if (instance->state.frame.data_count_bit == NICE_O_LONG_COUNT_BIT) {
      subghz_text_cat_printf(output, "Cert:%06lX\r\n", frame_cert(&instance->state.frame));
    } else if (instance->cert && (instance->cert_cnt < NICE_O_CERT_SENDS)) {
      subghz_text_cat_printf(
          output, "Cert:%06lX %u left\r\n", instance->cert, NICE_O_CERT_SENDS - instance->cert_cnt);
    }
  } else if (instance->state.frame.data_count_bit == NICE_ONE_COUNT_BIT) {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:%013llX%llX\r\n"
                           "Sn:%05lX\r\n"
                           "Cnt:%04lX Btn:%02X\r\n",
                           get_variant_name(instance->state.frame.data_count_bit, instance->o_code),
                           instance->state.frame.data_count_bit,
                           instance->state.frame.data,
                           instance->state.frame.data_2,
                           instance->state.frame.serial,
                           instance->state.frame.cnt,
                           instance->state.frame.btn);
  } else {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:0x%013llX\r\n"
                           "Sn:%05lX\r\n"
                           "Cnt:%04lX Btn:%02X\r\n",
                           get_variant_name(instance->state.frame.data_count_bit, instance->o_code),
                           instance->state.frame.data_count_bit,
                           instance->state.frame.data,
                           instance->state.frame.serial,
                           instance->state.frame.cnt,
                           instance->state.frame.btn);
  }
}

static void init_rx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_nice_flor_s_rx_t *instance = context;
  instance->ic = NICE_FLOR_S_IC_PLAIN;

  instance->skip_o_code = true;
  instance->nice_flor_s_rainbow_table_file_name = TABLE_PATH;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_nice_flor_s_tx_t *instance = context;
  instance->ic = NICE_FLOR_S_IC_PLAIN;

  instance->nice_flor_s_rainbow_table_file_name = TABLE_PATH;
}

const subghz_codec_ops_t g_subghz_nice_flor_s = {
    .decoder_size = sizeof(subghz_nice_flor_s_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_nice_flor_s_tx_t),
    .capacity = 3648,
    .repeat = 1,
    .init_tx = init_tx,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
