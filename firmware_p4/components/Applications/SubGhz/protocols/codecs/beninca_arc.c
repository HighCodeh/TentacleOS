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
// Upstream 4670a4cbe84a, lib/subghz/protocols/beninca_arc.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_BENINCA_ARC";

#define BENINCA_ARC_KEY_TYPE 9u

static const subghz_timing_t TIMING = {
    .te_short = 300,
    .te_long = 600,
    .te_delta = 155,
    .frame_bits = 128,
};

typedef enum {
  BENINCA_ARC_DECODER_START = 0,
  BENINCA_ARC_DECODER_HIGH_LEVEL,
  BENINCA_ARC_DECODER_LOW_LEVEL,
} subghz_beninca_arc_decoder_state_t;

typedef struct {
  subghz_codec_state_t state;
  subghz_keys_t *keystore;
} subghz_beninca_arc_rx_t;

typedef struct {
  subghz_codec_state_t state;
  subghz_keys_t *keystore;
} subghz_beninca_arc_tx_t;

static void get_subghz_protocol_beninca_arc_aes_key(subghz_keys_t *keystore, uint8_t *aes_key) {
  uint64_t mfkey = 0;
  for (subghz_key_t *manufacture_code = keystore->items;
       manufacture_code < keystore->items + keystore->count;
       ++manufacture_code) {
    if (manufacture_code->type == BENINCA_ARC_KEY_TYPE) {
      mfkey = manufacture_code->key;
      break;
    }
  }

  uint32_t derived_lo = (uint32_t)(mfkey & 0xFFFFFFFF);
  uint32_t derived_hi = (uint32_t)((mfkey >> 32) & 0xFFFFFFFF);

  uint64_t val64_a = ((uint64_t)derived_hi << 32) | derived_lo;
  for (uint8_t i = 0; i < 8; i++) {
    aes_key[i] = (val64_a >> (56 - i * 8)) & 0xFF;
  }

  uint32_t new_lo = ((derived_hi >> 24) & 0xFF) | ((derived_hi >> 8) & 0xFF00) |
                    ((derived_hi << 8) & 0xFF0000) | ((derived_hi << 24) & 0xFF000000);
  uint32_t new_hi = ((derived_lo >> 24) & 0xFF) | ((derived_lo >> 8) & 0xFF00) |
                    ((derived_lo << 8) & 0xFF0000) | ((derived_lo << 24) & 0xFF000000);

  uint64_t val64_b = ((uint64_t)new_hi << 32) | new_lo;
  for (uint8_t i = 0; i < 8; i++) {
    aes_key[i + 8] = (val64_b >> (56 - i * 8)) & 0xFF;
  }
}

static void reverse_bits_in_bytes(uint8_t *data, uint8_t len) {
  for (uint8_t i = 0; i < len; i++) {
    uint8_t byte = data[i];
    uint8_t step1 = ((byte & 0x55) << 1) | ((byte >> 1) & 0x55);
    uint8_t step2 = ((step1 & 0x33) << 2) | ((step1 >> 2) & 0x33);
    data[i] = ((step2 & 0x0F) << 4) | (step2 >> 4);
  }
}

static uint64_t decrypt_frame(subghz_frame_t *generic, subghz_keys_t *keystore) {
  // Beninca ARC Decoder
  // 01.2026 - @xMasterX (MMX) & @zero-mega

  // Decrypt data
  uint8_t encrypted_data[16];

  for (uint8_t i = 0; i < 8; i++) {
    encrypted_data[i] = (generic->data >> (56 - i * 8)) & 0xFF;
    encrypted_data[i + 8] = (generic->data_2 >> (56 - i * 8)) & 0xFF;
  }

  reverse_bits_in_bytes(encrypted_data, 16);

  uint8_t aes_key[16];
  get_subghz_protocol_beninca_arc_aes_key(keystore, aes_key);

  uint8_t decrypted[16];
  subghz_keys_aes128_ecb_decrypt(aes_key, encrypted_data, decrypted);
  memcpy(encrypted_data, decrypted, 16);

  // Serial number of remote
  generic->serial = ((uint32_t)encrypted_data[0] << 24) | ((uint32_t)encrypted_data[1] << 16) |
                    ((uint32_t)encrypted_data[2] << 8) | encrypted_data[3];

  // Button code
  generic->btn = encrypted_data[4];

  // Middle bytes contains mini counter that is increased while button is held
  // its value mostly stored in encrypted_data[9] but might be in other bytes as well
  // In order to support all variants we read all middle bytes as uint64_t
  // In case you have the remote with ARC rolling code please share RAW recording where you hold
  // button for 15+ sec with us to improve this part!
  uint64_t middle_bytes = 0;
  middle_bytes = ((uint64_t)encrypted_data[5] << 32) | ((uint64_t)encrypted_data[6] << 24) |
                 ((uint64_t)encrypted_data[7] << 16) | ((uint64_t)encrypted_data[8] << 8) |
                 encrypted_data[9];

  // 32-bit counter
  generic->cnt = ((uint32_t)encrypted_data[10] << 24) | ((uint32_t)encrypted_data[11] << 16) |
                 ((uint32_t)encrypted_data[12] << 8) | encrypted_data[13];
  // Fixed constant value AA 55
  generic->seed = ((uint16_t)encrypted_data[14] << 8) | encrypted_data[15];

  if (generic->saved_button == 0)
    generic->saved_button = generic->btn;

  return middle_bytes;
}

static void encrypt(subghz_frame_t *generic, subghz_keys_t *keystore, uint64_t middle_bytes) {
  // Beninca ARC Encoder
  // 01.2026 - @xMasterX (MMX) & @zero-mega
  // Encrypt data
  uint8_t plaintext[16];

  plaintext[0] = (generic->serial >> 24) & 0xFF;
  plaintext[1] = (generic->serial >> 16) & 0xFF;
  plaintext[2] = (generic->serial >> 8) & 0xFF;
  plaintext[3] = generic->serial & 0xFF;
  plaintext[4] = generic->btn;
  plaintext[5] = (middle_bytes >> 32) & 0xFF;
  plaintext[6] = (middle_bytes >> 24) & 0xFF;
  plaintext[7] = (middle_bytes >> 16) & 0xFF;
  plaintext[8] = (middle_bytes >> 8) & 0xFF;
  plaintext[9] = middle_bytes & 0xFF;
  plaintext[10] = (generic->cnt >> 24) & 0xFF;
  plaintext[11] = (generic->cnt >> 16) & 0xFF;
  plaintext[12] = (generic->cnt >> 8) & 0xFF;
  plaintext[13] = generic->cnt & 0xFF;
  plaintext[14] = (generic->seed >> 8) & 0xFF;
  plaintext[15] = generic->seed & 0xFF;

  uint8_t aes_key[16];
  get_subghz_protocol_beninca_arc_aes_key(keystore, aes_key);

  uint8_t encrypted[16];
  subghz_keys_aes128_ecb_encrypt(aes_key, plaintext, encrypted);
  memcpy(plaintext, encrypted, 16);

  reverse_bits_in_bytes(plaintext, 16);

  for (uint8_t i = 0; i < 8; i++) {
    generic->data = (generic->data << 8) | plaintext[i];
    generic->data_2 = (generic->data_2 << 8) | plaintext[i + 8];
  }
  return;
}

static void encoder_get_upload(subghz_beninca_arc_tx_t *instance, size_t *index) {
  size_t index_local = *index;

  // First part of data 64 bits
  for (uint8_t i = 64; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data, i - 1)) {
      instance->state.tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index_local++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      instance->state.tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index_local++] =
          subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }
  // Second part of data 64 bits - total 128bits data
  for (uint8_t i = 64; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data_2, i - 1)) {
      instance->state.tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index_local++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      instance->state.tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index_local++] =
          subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }
  // Add stop bit
  instance->state.tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  // Add gap between packets
  instance->state.tx.upload[index_local++] =
      subghz_pulse_make(false, (uint32_t)TIMING.te_long * 15);

  *index = index_local;
}

static void encoder_prepare_packets(subghz_beninca_arc_tx_t *instance) {
  // Counter increment

  if ((instance->state.frame.cnt + 1) > 0xFFFFFFFF) {
    instance->state.frame.cnt = 0;
  } else {
    instance->state.frame.cnt += 1;
  }
  // Index for upload array
  size_t index = 0;

  instance->state.frame.btn = instance->state.frame.saved_button;

  // Make 3 packets with different mini counter values - 2, 4, 6
  for (uint8_t i = 0; i < 3; i++) {
    encrypt(&instance->state.frame, instance->keystore, (uint64_t)((i + 1) * 2));
    encoder_get_upload(instance, &index);
  }
  // Set final size of upload array
  instance->state.tx.size_upload = index;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_beninca_arc_tx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      break;
    }

    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | key_data[i];
    }

    decrypt_frame(&instance->state.frame, instance->keystore);

    encoder_prepare_packets(instance);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data_2 >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->state.tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

/* The mini counter rotates for as long as the button is held, so every parcel of one
 * press is a different frame. Decode first and hash the serial instead. */

static void feed(void *context, bool level, uint32_t duration) {
  subghz_beninca_arc_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case BENINCA_ARC_DECODER_START:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 16) < TIMING.te_delta * 15)) {
        // GAP (9300 +- 2325 us) found switch to next state
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = BENINCA_ARC_DECODER_HIGH_LEVEL;
        break;
      }
      // No GAP so stay in current state
      break;
    case BENINCA_ARC_DECODER_HIGH_LEVEL:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = BENINCA_ARC_DECODER_LOW_LEVEL;
        // Check if we have collected enough bits
        if ((instance->state.rx.decode_count_bit == (TIMING.frame_bits / 2)) &&
            (instance->state.rx.decode_data != 0)) {
          // Half data captured 64 bits
          instance->state.frame.data = instance->state.rx.decode_data;
          instance->state.rx.decode_data = 0;
        } else if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
          // Full data captured 128 bits
          instance->state.frame.data_2 = instance->state.rx.decode_data;
          instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
          instance->state.rx.parser_step = BENINCA_ARC_DECODER_START;

          subghz_codec_emit(&instance->state);

          break;
        }
      } else {
        instance->state.rx.parser_step = BENINCA_ARC_DECODER_START;
      }
      break;
    case BENINCA_ARC_DECODER_LOW_LEVEL:
      if (!level) {
        // Bit 1 is short and long timing = 300us HIGH (te_last) and 600us LOW
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = BENINCA_ARC_DECODER_HIGH_LEVEL;
          // Bit 0 is long and short timing = 600us HIGH (te_last) and 300us LOW
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = BENINCA_ARC_DECODER_HIGH_LEVEL;
        } else {
          instance->state.rx.parser_step = BENINCA_ARC_DECODER_START;
        }
        break;
      } else {
        instance->state.rx.parser_step = BENINCA_ARC_DECODER_START;
        break;
      }
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_beninca_arc_rx_t *instance = context;

  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->state.frame.data_2 = instance->state.frame.data_2 << 8 | key_data[i];
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_beninca_arc_rx_t *instance = context;

  uint64_t middle_bytes_dec = decrypt_frame(&instance->state.frame, instance->keystore);

  subghz_text_printf(output,
                     "%s %db\r\n"
                     "Key1:%08llX\r\n"
                     "Key2:%08llX\r\n"
                     "Sn:%08lX Btn:%02X\r\n"
                     "Mc:%0lX Cnt:%0lX\r\n"
                     "Fx:%04lX",
                     instance->state.frame.protocol_name,
                     instance->state.frame.data_count_bit,
                     instance->state.frame.data,
                     instance->state.frame.data_2,
                     instance->state.frame.serial,
                     instance->state.frame.btn,
                     (uint32_t)(middle_bytes_dec & 0xFFFFFFFF),
                     instance->state.frame.cnt,
                     instance->state.frame.seed & 0xFFFF);
}

static void init_rx(void *context, subghz_keys_t *keys) {
  subghz_beninca_arc_rx_t *instance = context;
  instance->keystore = keys;
  instance->state.rx.parser_step = BENINCA_ARC_DECODER_START;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  subghz_beninca_arc_tx_t *instance = context;
  instance->keystore = keys;
}

const subghz_codec_ops_t g_subghz_beninca_arc = {
    .decoder_size = sizeof(subghz_beninca_arc_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_beninca_arc_tx_t),
    .capacity = 800,
    .repeat = 1,
    .init_tx = init_tx,
    .feed = feed,
    .save = subghz_frame_save_pair,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
