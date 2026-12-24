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
// Upstream 4670a4cbe84a, lib/subghz/protocols/alutech_at_4n.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"
#include "tos_storage_paths.h"

#define TABLE_PATH TOS_PATH_SUBGHZ_ASSETS "/alutech_at_4n"

static const char *TAG __attribute__((unused)) = "SUBGHZ_ALUTECH_AT_4N";

#define SUBGHZ_NO_ALUTECH_AT_4N_RAINBOW_TABLE         0xFFFFFFFFFFFFFFFF
#define SUBGHZ_ALUTECH_AT_4N_RAINBOW_TABLE_SIZE_BYTES 32

// Upload entries for one 72-bit frame: 24 preamble + 128 data + 16 crc.
// Smart modes store only the unique counters (at most 6 = 1008 timings = 4032 B,
// inside SUBGHZ_TX_MIN_FREE_BLOCK_DEFAULT) and repeat each frame in yield().
#define ALUTECH_AT_4N_UPLOAD_FRAME    168u
#define ALUTECH_AT_4N_PACK_MAX_FRAMES 6u
// Extra silence between consecutive counter steps inside a smart pack (~18.4ms total vs ~16.4ms
// intra-frame)
#define ALUTECH_AT_4N_PACK_STEP_GAP_EXTRA_US 2000u

static const subghz_timing_t TIMING = {
    .te_short = 400,
    .te_long = 800,
    .te_delta = 140,
    .frame_bits = 72,
};

typedef struct {
  subghz_codec_state_t state;
  uint32_t crc;
  uint16_t header_count;

  const char *alutech_at_4n_rainbow_table_file_name;
} subghz_alutech_at_4n_rx_t;

typedef struct {
  subghz_codec_state_t state;
  const char *alutech_at_4n_rainbow_table_file_name;
  uint32_t crc;
  size_t upload_max;
  uint8_t pack_repeats[ALUTECH_AT_4N_PACK_MAX_FRAMES];
  uint8_t pack_count;
  uint8_t pack_frame;
  uint8_t pack_repeat;
} subghz_alutech_at_4n_tx_t;

typedef enum {
  ALUTECH_AT_4N_RESET = 0,
  ALUTECH_AT_4N_CHECK_PREAMBULA,
  ALUTECH_AT_4N_SAVE_DURATION,
  ALUTECH_AT_4N_CHECK_DURATION,
} subghz_alutech_at_4n_decoder_step_t;

static uint8_t s_alutech_at4n_counter_mode = 0;

static void remote_controller(subghz_frame_t *instance, uint8_t crc, const char *file_name);

static void tx_upload_reserve(subghz_alutech_at_4n_tx_t *instance, size_t size) {
  if (instance->upload_max >= size) {
    return;
  }

  instance->state.tx.upload = subghz_workspace_alloc(size * sizeof(subghz_pulse_t));
  instance->upload_max = size;
}

static subghz_pulse_t next_pulse(void *context) {
  subghz_alutech_at_4n_tx_t *instance = context;

  if (instance->state.tx.repeat == 0 || !instance->state.tx.is_running) {
    instance->state.tx.is_running = false;
    return subghz_pulse_end();
  }

  const size_t frame_start = (size_t)instance->pack_frame * ALUTECH_AT_4N_UPLOAD_FRAME;
  subghz_pulse_t ret = instance->state.tx.upload[frame_start + instance->state.tx.front];

  if (++instance->state.tx.front == ALUTECH_AT_4N_UPLOAD_FRAME) {
    instance->state.tx.front = 0;
    if (--instance->pack_repeat == 0) {
      if (++instance->pack_frame == instance->pack_count) {
        instance->state.tx.repeat--;
        instance->pack_frame = 0;
      } else {
        ret.duration += ALUTECH_AT_4N_PACK_STEP_GAP_EXTRA_US;
      }
      instance->pack_repeat = instance->pack_repeats[instance->pack_frame];
    }
  }

  return ret;
}

static uint32_t get_magic_data_from_buffer(uint8_t *buffer,
                                           uint8_t number_alutech_at_4n_magic_data) {
  uint32_t address = number_alutech_at_4n_magic_data * sizeof(uint32_t);
  uint32_t alutech_at_4n_magic_data = 0;

  for (size_t i = address; i < (address + sizeof(uint32_t)); i++) {
    alutech_at_4n_magic_data = (alutech_at_4n_magic_data << 8) | buffer[i];
  }

  return alutech_at_4n_magic_data;
}

static uint8_t compute_crc(uint64_t data) {
  uint8_t *p = (uint8_t *)&data;
  uint8_t crc = 0xff;
  for (uint8_t y = 0; y < 8; y++) {
    crc = crc ^ p[y];
    for (uint8_t i = 0; i < 8; i++) {
      if ((crc & 0x80) != 0) {
        crc <<= 1;
        crc ^= 0x31;
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}

static uint8_t decrypt_data_crc(uint8_t data) {
  uint8_t crc = data;
  for (uint8_t i = 0; i < 8; i++) {
    if ((crc & 0x80) != 0) {
      crc <<= 1;
      crc ^= 0x31;
    } else {
      crc <<= 1;
    }
  }
  return ~crc;
}

static uint64_t decrypt_frame(uint64_t data, const char *file_name) {
  // load and decrypt rainbow table from file to buffer array in RAM
  if (!file_name)
    return SUBGHZ_NO_ALUTECH_AT_4N_RAINBOW_TABLE;

  uint8_t buffer[SUBGHZ_ALUTECH_AT_4N_RAINBOW_TABLE_SIZE_BYTES] = {0};
  uint8_t *buffer_ptr = (uint8_t *)&buffer;

  if (!subghz_keys_raw_get_data(file_name, 0, buffer, sizeof(buffer))) {
    return SUBGHZ_NO_ALUTECH_AT_4N_RAINBOW_TABLE;
  }

  uint8_t *p = (uint8_t *)&data;
  uint32_t data1 = (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
  uint32_t data2 = (uint32_t)p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7];
  uint32_t data3 = 0;
  uint32_t magic_data[] = {get_magic_data_from_buffer(buffer_ptr, 0),
                           get_magic_data_from_buffer(buffer_ptr, 1),
                           get_magic_data_from_buffer(buffer_ptr, 2),
                           get_magic_data_from_buffer(buffer_ptr, 3),
                           get_magic_data_from_buffer(buffer_ptr, 4),
                           get_magic_data_from_buffer(buffer_ptr, 5)};

  uint32_t i = magic_data[0];
  do {
    data2 =
        data2 - ((magic_data[1] + (data1 << 4)) ^ ((magic_data[2] + (data1 >> 5)) ^ (data1 + i)));
    data3 = data2 + i;
    i += magic_data[3];
    data1 = data1 - ((magic_data[4] + (data2 << 4)) ^ ((magic_data[5] + (data2 >> 5)) ^ data3));
  } while (i != 0);

  p[0] = (uint8_t)(data1 >> 24);
  p[1] = (uint8_t)(data1 >> 16);
  p[3] = (uint8_t)data1;
  p[4] = (uint8_t)(data2 >> 24);
  p[5] = (uint8_t)(data2 >> 16);
  p[2] = (uint8_t)(data1 >> 8);
  p[6] = (uint8_t)(data2 >> 8);
  p[7] = (uint8_t)data2;

  return data;
}

static uint64_t encrypt_buf(uint64_t data, uint8_t *buffer_ptr) {
  uint8_t *p = (uint8_t *)&data;
  uint32_t data1 = 0;
  uint32_t data2 = (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
  uint32_t data3 = p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7];
  uint32_t magic_data[] = {get_magic_data_from_buffer(buffer_ptr, 6),
                           get_magic_data_from_buffer(buffer_ptr, 4),
                           get_magic_data_from_buffer(buffer_ptr, 5),
                           get_magic_data_from_buffer(buffer_ptr, 1),
                           get_magic_data_from_buffer(buffer_ptr, 2),
                           get_magic_data_from_buffer(buffer_ptr, 0)};

  do {
    data1 = data1 + magic_data[0];
    data2 = data2 +
            ((magic_data[1] + (data3 << 4)) ^ ((magic_data[2] + (data3 >> 5)) ^ (data1 + data3)));
    data3 = data3 +
            ((magic_data[3] + (data2 << 4)) ^ ((magic_data[4] + (data2 >> 5)) ^ (data1 + data2)));
  } while (data1 != magic_data[5]);
  p[0] = (uint8_t)(data2 >> 24);
  p[1] = (uint8_t)(data2 >> 16);
  p[3] = (uint8_t)data2;
  p[4] = (uint8_t)(data3 >> 24);
  p[5] = (uint8_t)(data3 >> 16);
  p[2] = (uint8_t)(data2 >> 8);
  p[6] = (uint8_t)(data3 >> 8);
  p[7] = (uint8_t)data3;

  return data;
}

static uint64_t encrypt(uint64_t data, const char *file_name) {
  // load and decrypt rainbow table from file to buffer array in RAM
  if (!file_name)
    return SUBGHZ_NO_ALUTECH_AT_4N_RAINBOW_TABLE;

  uint8_t buffer[SUBGHZ_ALUTECH_AT_4N_RAINBOW_TABLE_SIZE_BYTES] = {0};

  if (!subghz_keys_raw_get_data(
          file_name, 0, buffer, SUBGHZ_ALUTECH_AT_4N_RAINBOW_TABLE_SIZE_BYTES)) {
    return SUBGHZ_NO_ALUTECH_AT_4N_RAINBOW_TABLE;
  }

  return encrypt_buf(data, buffer);
}

static void pack_key(subghz_alutech_at_4n_tx_t *instance, uint8_t btn, uint8_t *table_buf) {
  uint8_t crc = decrypt_data_crc((uint8_t)(instance->state.frame.cnt & 0xFF));
  uint64_t data = (uint64_t)crc << 56 | (uint64_t)instance->state.frame.serial << 24 |
                  (uint32_t)instance->state.frame.cnt << 8 | btn;

  data = table_buf ? encrypt_buf(data, table_buf)
                   : encrypt(data, instance->alutech_at_4n_rainbow_table_file_name);
  crc = compute_crc(data);
  instance->state.frame.data = subghz_bits_reverse_key(data, 64);
  instance->crc = subghz_bits_reverse_key(crc, 8);
}

static void step_counter_default(subghz_alutech_at_4n_tx_t *instance) {
  if ((instance->state.frame.cnt + 1) > 0xFFFF) {
    instance->state.frame.cnt = 0;
  } else {
    instance->state.frame.cnt += 1;
  }
}

static bool gen_data(subghz_alutech_at_4n_tx_t *instance, uint8_t btn) {
  uint64_t data = subghz_bits_reverse_key(instance->state.frame.data, 64);

  data = decrypt_frame(data, instance->alutech_at_4n_rainbow_table_file_name);
  uint8_t crc = data >> 56;
  if (crc == decrypt_data_crc((uint8_t)((data >> 8) & 0xFF))) {
    instance->state.frame.btn = (uint8_t)data & 0xFF;
    instance->state.frame.cnt = (uint16_t)(data >> 8) & 0xFFFF;
    instance->state.frame.serial = (uint32_t)(data >> 24) & 0xFFFFFFFF;
  }

  step_counter_default(instance);
  pack_key(instance, btn, NULL);
  return true;
}

static size_t tx_encode_frame(subghz_alutech_at_4n_tx_t *instance, size_t index) {
  SUBGHZ_REQUIRE(index + ALUTECH_AT_4N_UPLOAD_FRAME <= instance->upload_max);

  // Send preambula
  for (uint8_t i = 0; i < 12; ++i) {
    instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);  // 1
    instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short); // 0
  }

  instance->state.tx.upload[index - 1].duration += (uint32_t)TIMING.te_short * 9;

  for (uint8_t i = 64; i > 0; --i) {
    if (SUBGHZ_BIT(instance->state.frame.data, i - 1)) {
      // 1
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      // 0
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }
  // Send crc
  for (uint8_t i = 8; i > 0; --i) {
    if (SUBGHZ_BIT(instance->crc, i - 1)) {
      // 1
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    } else {
      // 0
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    }
  }
  // Inter-frame silence
  instance->state.tx.upload[index - 1].duration += (uint32_t)TIMING.te_long * 20;

  return index;
}

static bool build_waveform(subghz_alutech_at_4n_tx_t *instance, uint8_t btn) {
  if (instance->state.frame.saved_button == 0)
    instance->state.frame.saved_button = btn;

  btn = instance->state.frame.saved_button;

  instance->state.tx.front = 0;

  if (s_alutech_at4n_counter_mode == 0) {
    if (!gen_data(instance, btn)) {
      return false;
    }
    tx_upload_reserve(instance, ALUTECH_AT_4N_UPLOAD_FRAME);
    instance->pack_count = 1;
    instance->pack_repeats[0] = 1;
    instance->pack_frame = 0;
    instance->pack_repeat = 1;
    instance->state.tx.size_upload = tx_encode_frame(instance, 0);
    return true;
  }

  uint8_t table_buf[SUBGHZ_ALUTECH_AT_4N_RAINBOW_TABLE_SIZE_BYTES] = {0};
  uint8_t *table_ptr = NULL;
  if (instance->alutech_at_4n_rainbow_table_file_name &&
      subghz_keys_raw_get_data(instance->alutech_at_4n_rainbow_table_file_name,
                               0,
                               table_buf,
                               SUBGHZ_ALUTECH_AT_4N_RAINBOW_TABLE_SIZE_BYTES)) {
    table_ptr = table_buf;
  }

  size_t index = 0;
  if (s_alutech_at4n_counter_mode == 1) {
    // Mode 1 (MCSW-3.3M smart clone, 3-press cycle):
    // Press 1: 0x0000 (x4)
    // Press 2: 0x0001 (x4)
    // Press 3: 0xFFFE (x4) -> 0xFFFF (x4) in a single press to resync across wrap
    instance->state.tx.repeat = 1;
    if (instance->state.frame.cnt == 0xFFFF) {
      instance->state.frame.cnt = 0x0000;
      tx_upload_reserve(instance, ALUTECH_AT_4N_UPLOAD_FRAME);
      pack_key(instance, btn, table_ptr);
      index = tx_encode_frame(instance, 0);
      instance->pack_count = 1;
      instance->pack_repeats[0] = 4;
    } else if (instance->state.frame.cnt == 0x0000) {
      instance->state.frame.cnt = 0x0001;
      tx_upload_reserve(instance, ALUTECH_AT_4N_UPLOAD_FRAME);
      pack_key(instance, btn, table_ptr);
      index = tx_encode_frame(instance, 0);
      instance->pack_count = 1;
      instance->pack_repeats[0] = 4;
    } else {
      tx_upload_reserve(instance, 2u * ALUTECH_AT_4N_UPLOAD_FRAME);
      instance->state.frame.cnt = 0xFFFE;
      pack_key(instance, btn, table_ptr);
      index = tx_encode_frame(instance, 0);
      instance->state.frame.cnt = 0xFFFF;
      pack_key(instance, btn, table_ptr);
      index = tx_encode_frame(instance, index);
      instance->pack_count = 2;
      instance->pack_repeats[0] = 4;
      instance->pack_repeats[1] = 4;
    }
  } else {
    // Mode 2 (smart pack, every press sends 0x0000..0x0005 back to back):
    // 0000(x2) -> 0001(x2) -> 0002(x2) -> 0003(x2) -> 0004(x3) -> 0005(x3)
    // Base counter is preserved in the file.
    static const uint8_t smart2_repeats[ALUTECH_AT_4N_PACK_MAX_FRAMES] = {2, 2, 2, 2, 3, 3};
    const uint16_t base_cnt = instance->state.frame.cnt;
    instance->state.tx.repeat = 1;
    tx_upload_reserve(instance, ALUTECH_AT_4N_PACK_MAX_FRAMES * ALUTECH_AT_4N_UPLOAD_FRAME);
    for (uint8_t i = 0; i < ALUTECH_AT_4N_PACK_MAX_FRAMES; i++) {
      instance->state.frame.cnt = i;
      pack_key(instance, btn, table_ptr);
      index = tx_encode_frame(instance, index);
      instance->pack_repeats[i] = smart2_repeats[i];
    }
    instance->pack_count = ALUTECH_AT_4N_PACK_MAX_FRAMES;
    // Restore base counter into the key written back to the file
    instance->state.frame.cnt = base_cnt;
    pack_key(instance, btn, table_ptr);
  }

  instance->pack_frame = 0;
  instance->pack_repeat = instance->pack_repeats[0];
  instance->state.tx.size_upload = index;
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_alutech_at_4n_tx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }

    if (!subghz_fields_read_uint32(fields, "CRC", (uint32_t *)&instance->crc, 1)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_alutech_at4n_counter_mode = (uint8_t)tmp_counter_mode;
    } else {
      s_alutech_at4n_counter_mode = 0;
    }

    remote_controller(
        &instance->state.frame, instance->crc, instance->alutech_at_4n_rainbow_table_file_name);

    build_waveform(instance, instance->state.frame.btn);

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
    if (!subghz_fields_rewind(fields)) {
      break;
    }
    if (!subghz_fields_update_uint32(fields, "CRC", &instance->crc, 1)) {
      break;
    }

    instance->state.tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_alutech_at_4n_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case ALUTECH_AT_4N_RESET:
      if ((level) && DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        instance->state.rx.parser_step = ALUTECH_AT_4N_CHECK_PREAMBULA;
        instance->header_count++;
      }
      break;
    case ALUTECH_AT_4N_CHECK_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->state.rx.parser_step = ALUTECH_AT_4N_RESET;
        break;
      }
      if ((instance->header_count > 9) &&
          (DURATION_DIFF(duration, TIMING.te_short * 10) < TIMING.te_delta * 10)) {
        // Found header
        instance->state.rx.parser_step = ALUTECH_AT_4N_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
      } else {
        instance->state.rx.parser_step = ALUTECH_AT_4N_RESET;
        instance->header_count = 0;
      }
      break;
    case ALUTECH_AT_4N_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = ALUTECH_AT_4N_CHECK_DURATION;
      }
      break;
    case ALUTECH_AT_4N_CHECK_DURATION:
      if (!level) {
        if (duration >= ((uint32_t)TIMING.te_short * 2 + TIMING.te_delta)) {
          // add last bit
          if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->state.rx, 1);
          } else if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) <
                     TIMING.te_delta * 2) {
            subghz_bits_add_bit(&instance->state.rx, 0);
          }

          // Found end TX
          instance->state.rx.parser_step = ALUTECH_AT_4N_RESET;
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            if (instance->state.frame.data != instance->state.frame.data_2) {
              instance->state.frame.data = instance->state.frame.data_2;

              instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
              instance->crc = instance->state.rx.decode_data;

              subghz_codec_emit(&instance->state);
            }
            instance->state.rx.decode_data = 0;
            instance->state.rx.decode_count_bit = 0;
            instance->header_count = 0;
          }
          break;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta * 2)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          if (instance->state.rx.decode_count_bit == 64) {
            instance->state.frame.data_2 = instance->state.rx.decode_data;
            instance->state.rx.decode_data = 0;
          }
          instance->state.rx.parser_step = ALUTECH_AT_4N_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) <
                    TIMING.te_delta * 2) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          if (instance->state.rx.decode_count_bit == 64) {
            instance->state.frame.data_2 = instance->state.rx.decode_data;
            instance->state.rx.decode_data = 0;
          }
          instance->state.rx.parser_step = ALUTECH_AT_4N_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = ALUTECH_AT_4N_RESET;
          instance->header_count = 0;
        }
      } else {
        instance->state.rx.parser_step = ALUTECH_AT_4N_RESET;
        instance->header_count = 0;
      }
      break;
  }
}

static void remote_controller(subghz_frame_t *instance, uint8_t crc, const char *file_name) {
  bool status = false;
  uint64_t data = subghz_bits_reverse_key(instance->data, 64);
  crc = subghz_bits_reverse_key(crc, 8);

  if (crc == compute_crc(data)) {
    data = decrypt_frame(data, file_name);
    status = true;
  }

  if (status && ((uint8_t)(data >> 56) == decrypt_data_crc((uint8_t)((data >> 8) & 0xFF)))) {
    instance->btn = (uint8_t)data & 0xFF;
    instance->cnt = (uint16_t)(data >> 8) & 0xFFFF;
    instance->serial = (uint32_t)(data >> 24) & 0xFFFFFFFF;
  }

  if (!status) {
    instance->btn = 0;
    instance->cnt = 0;
    instance->serial = 0;
  }
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_alutech_at_4n_rx_t *instance = context;
  esp_err_t res = subghz_frame_write(&instance->state.frame, fields);
  if (!subghz_fields_rewind(fields)) {
    res = ESP_ERR_INVALID_ARG;
  }
  if ((res == ESP_OK) && !subghz_fields_update_uint32(fields, "CRC", &instance->crc, 1)) {
    res = ESP_ERR_INVALID_ARG;
  }
  return res;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_alutech_at_4n_rx_t *instance = context;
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
    if (!subghz_fields_read_uint32(fields, "CRC", (uint32_t *)&instance->crc, 1)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint32_t tmp_counter_mode;
    if (subghz_fields_read_uint32(fields, "CounterMode", &tmp_counter_mode, 1)) {
      s_alutech_at4n_counter_mode = (uint8_t)tmp_counter_mode;
    } else {
      s_alutech_at4n_counter_mode = 0;
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_alutech_at_4n_rx_t *instance = context;
  remote_controller(
      &instance->state.frame, instance->crc, instance->alutech_at_4n_rainbow_table_file_name);
  uint32_t code_found_hi = instance->state.frame.data >> 32;
  uint32_t code_found_lo = instance->state.frame.data & 0x00000000ffffffff;

  subghz_text_cat_printf(output,
                         "%s\r\n"
                         "Key:0x%08lX%08lX\nCRC:%02X  %dbit\r\n"
                         "Sn:0x%08lX  Btn:0x%01X\r\n"
                         "Cnt:%04lX\r\n",
                         instance->state.frame.protocol_name,
                         code_found_hi,
                         code_found_lo,
                         (uint8_t)instance->crc,
                         instance->state.frame.data_count_bit,
                         instance->state.frame.serial,
                         instance->state.frame.btn,
                         instance->state.frame.cnt);
}

static void init_rx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_alutech_at_4n_rx_t *instance = context;
  instance->alutech_at_4n_rainbow_table_file_name = TABLE_PATH;
}

static void init_tx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_alutech_at_4n_tx_t *instance = context;
  instance->upload_max = ALUTECH_AT_4N_UPLOAD_FRAME;
  instance->pack_count = 1;
  instance->pack_repeats[0] = 1;

  instance->pack_repeat = 1;
  instance->alutech_at_4n_rainbow_table_file_name = TABLE_PATH;
}

const subghz_codec_ops_t g_subghz_alutech_at_4n = {
    .decoder_size = sizeof(subghz_alutech_at_4n_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_alutech_at_4n_tx_t),
    .capacity = ALUTECH_AT_4N_UPLOAD_FRAME,
    .repeat = 3,
    .init_tx = init_tx,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
    .next = next_pulse,
};
