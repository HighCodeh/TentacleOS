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
// Upstream 4670a4cbe84a, lib/subghz/protocols/faac_slh.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"
#include "subghz_keeloq_frame.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_FAAC_SLH";

static const subghz_timing_t TIMING = {
    .te_short = 255,
    .te_long = 595,
    .te_delta = 100,
    .frame_bits = 64,
};

static uint32_t s_temp_fix_backup = 0;
static uint32_t s_temp_counter_backup = 0;
static bool s_faac_prog_mode = false;
static bool s_allow_zero_seed = false;

typedef struct {
  subghz_codec_state_t state;
  subghz_keys_t *keystore;
  const char *manufacture_name;

  subghz_text_t *manufacture_from_file;
} subghz_faac_slh_rx_t;

typedef struct {
  subghz_codec_state_t state;
  subghz_keys_t *keystore;
  const char *manufacture_name;

  subghz_text_t *manufacture_from_file;
} subghz_faac_slh_tx_t;

typedef enum {
  FAAC_SLH_RESET = 0,
  FAAC_SLH_FOUND_PREAMBULA,
  FAAC_SLH_SAVE_DURATION,
  FAAC_SLH_CHECK_DURATION,
} subghz_faac_slh_decoder_step_t;

static void check_remote_controller(subghz_frame_t *instance,
                                    subghz_keys_t *keystore,
                                    const char **manufacture_name,
                                    const char *manufacture_from_file);

static uint64_t
get_key(subghz_keys_t *keystore, const char *wanted, const char **manufacture_name) {
  uint64_t faac_key = 0;
  const char *faac_name = NULL;
  if (!wanted || (*wanted == '\0'))
    wanted = "FAAC_SLH";

  for (subghz_key_t *manufacture_code = keystore->items;
       manufacture_code < keystore->items + keystore->count;
       ++manufacture_code) {
    if (manufacture_code->type != KEELOQ_LEARNING_FAAC)
      continue;
    const char *name = manufacture_code->name;
    if (strcmp(name, wanted) == 0) {
      *manufacture_name = name;
      return manufacture_code->key;
    }
    // Fall back to Faac when the file names something this keystore lacks
    if (strcmp(name, "FAAC_SLH") == 0) {
      faac_key = manufacture_code->key;
      faac_name = name;
    }
  }
  if (faac_name)
    *manufacture_name = faac_name;
  return faac_key;
}

static bool encrypt(subghz_faac_slh_tx_t *instance) {
  uint32_t fix = instance->state.frame.serial << 4 | instance->state.frame.btn;
  uint32_t hop = 0;
  uint32_t decrypt = 0;
  uint64_t man = 0;
  char fixx[8] = {};
  int shiftby = 32;

  for (int i = 0; i < 8; i++) {
    fixx[i] = (fix >> (shiftby -= 4)) & 0xF;
  }

  if ((instance->state.frame.cnt % 2) == 0) {
    decrypt = (uint32_t)fixx[6] << 28 | (uint32_t)fixx[7] << 24 | fixx[5] << 20 |
              (instance->state.frame.cnt & 0xFFFFF);
  } else {
    decrypt = (uint32_t)fixx[2] << 28 | (uint32_t)fixx[3] << 24 | fixx[4] << 20 |
              (instance->state.frame.cnt & 0xFFFFF);
  }
  // Transmit with the manufacturer the file named, FAAC_SLH otherwise
  const char *wanted = instance->manufacture_name;
  const char *used = NULL;
  uint64_t key = get_key(instance->keystore, wanted, &used);
  if (used)
    instance->manufacture_name = used;
  if (key) {
    // FAAC Learning
    man = subghz_keeloq_frame_faac_learning(instance->state.frame.seed, key);
    hop = subghz_keeloq_frame_encrypt(decrypt, man);
  }
  if (hop) {
    instance->state.frame.data = (uint64_t)fix << 32 | hop;
  }
  return true;
}

static bool gen_data(subghz_faac_slh_tx_t *instance) {
  // else work as standart

  // If we are using UP button - generate programming mode key and send it, otherwise - send regular
  // key if possible
  if (!s_allow_zero_seed && (instance->state.frame.seed == 0x0)) {
    // Do not generate new data, send data from buffer
    return true;
  }
  // If we are in prog mode and regular Send button is used - Do not generate new data, send data
  // from buffer
  if ((s_faac_prog_mode == true) && (instance->state.frame.serial == 0x0) &&
      (instance->state.frame.btn == 0x0) && (s_temp_fix_backup == 0x0)) {
    return true;
  }
  // Restore main remote data when we exit programming mode
  if ((instance->state.frame.serial == 0x0) && (instance->state.frame.btn == 0x0) &&
      (s_temp_fix_backup != 0x0) && !s_faac_prog_mode) {
    instance->state.frame.serial = s_temp_fix_backup >> 4;
    instance->state.frame.btn = s_temp_fix_backup & 0xF;
    if (s_temp_counter_backup != 0x0) {
      instance->state.frame.cnt = s_temp_counter_backup;
    }
  }

  if (s_allow_zero_seed || (instance->state.frame.seed != 0x0)) {
    if ((instance->state.frame.cnt + 1) > 0xFFFFF) {
      instance->state.frame.cnt = 0;
    } else {
      instance->state.frame.cnt += 1;
    }
  }

  return encrypt(instance);
}

static bool build_waveform(subghz_faac_slh_tx_t *instance) {
  gen_data(instance);
  size_t index = 0;
  size_t size_upload = 2 + (instance->state.frame.data_count_bit * 2);
  if (size_upload > instance->state.tx.size_upload)
    return false;
  instance->state.tx.size_upload = size_upload;

  instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long * 2);
  instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long * 2);

  for (uint8_t i = instance->state.frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->state.frame.data, i - 1)) {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->state.tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->state.tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_faac_slh_tx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }
    uint8_t seed_data[sizeof(uint32_t)] = {0};
    for (size_t i = 0; i < sizeof(uint32_t); i++) {
      seed_data[sizeof(uint32_t) - i - 1] = (instance->state.frame.seed >> i * 8) & 0xFF;
    }
    if (!subghz_fields_read_hex(fields, "Seed", seed_data, sizeof(uint32_t))) {
      break;
    }
    bool tmp_allow_zero_seed;
    if (subghz_fields_read_bool(fields, "AllowZeroSeed", &tmp_allow_zero_seed, 1)) {
      s_allow_zero_seed = true;
    } else {
      s_allow_zero_seed = false;
    }

    instance->state.frame.seed =
        (uint32_t)seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 | seed_data[3];

    // Optional. Pins the signal to one of the FAAC SLH manufacturers; without it the
    // manufacturer is recovered from the signal. Read from the top of the file so the
    // key may sit anywhere, and rewind after so later reads still see everything.
    if (!subghz_fields_rewind(fields)) {
      break;
    }
    if (!subghz_fields_read_string(fields, "Manufacture", instance->manufacture_from_file)) {
      instance->manufacture_from_file->text[0] = 0;
    }
    if (!subghz_fields_rewind(fields)) {
      break;
    }

    check_remote_controller(&instance->state.frame,
                            instance->keystore,
                            &instance->manufacture_name,
                            instance->manufacture_from_file->text);

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);

    build_waveform(instance);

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

    instance->state.tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_faac_slh_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case FAAC_SLH_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_long * 2) < TIMING.te_delta * 3)) {
        instance->state.rx.parser_step = FAAC_SLH_FOUND_PREAMBULA;
      }
      break;
    case FAAC_SLH_FOUND_PREAMBULA:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_long * 2) < TIMING.te_delta * 3)) {
        instance->state.rx.parser_step = FAAC_SLH_SAVE_DURATION;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
      } else {
        instance->state.rx.parser_step = FAAC_SLH_RESET;
      }
      break;
    case FAAC_SLH_SAVE_DURATION:
      if (level) {
        if (duration >= ((uint32_t)TIMING.te_short * 3 + TIMING.te_delta)) {
          instance->state.rx.parser_step = FAAC_SLH_FOUND_PREAMBULA;
          if (instance->state.rx.decode_count_bit == TIMING.frame_bits) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          break;
        } else {
          instance->state.rx.te_last = duration;
          instance->state.rx.parser_step = FAAC_SLH_CHECK_DURATION;
        }
      } else {
        instance->state.rx.parser_step = FAAC_SLH_RESET;
      }
      break;
    case FAAC_SLH_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = FAAC_SLH_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = FAAC_SLH_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = FAAC_SLH_RESET;
        }
      } else {
        instance->state.rx.parser_step = FAAC_SLH_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_frame_t *instance,
                                    subghz_keys_t *keystore,
                                    const char **manufacture_name,
                                    const char *manufacture_from_file) {
  uint32_t code_fix = instance->data >> 32;
  uint32_t code_hop = instance->data & 0xFFFFFFFF;
  uint32_t decrypt = 0;

  uint8_t data_tmp = 0;
  uint8_t data_prg[8];
  data_prg[0] = (code_hop & 0xFF);
  data_prg[1] = ((code_hop >> 8) & 0xFF);
  data_prg[2] = ((code_hop >> 16) & 0xFF);
  data_prg[3] = (code_hop >> 24);
  data_prg[4] = (code_fix & 0xFF);
  data_prg[5] = ((code_fix >> 8) & 0xFF);
  data_prg[6] = ((code_fix >> 16) & 0xFF);
  data_prg[7] = (code_fix >> 24);

  if (((data_prg[7] == 0x52) && (data_prg[6] == 0x0F) && (data_prg[0] == 0x00))) {
    s_faac_prog_mode = true;
    // ProgMode ON
    for (uint8_t i = data_prg[1] & 0xF; i != 0; i--) {
      data_tmp = data_prg[2];

      data_prg[2] = data_prg[2] >> 1 | (data_prg[3] & 1) << 7;
      data_prg[3] = data_prg[3] >> 1 | (data_prg[4] & 1) << 7;
      data_prg[4] = data_prg[4] >> 1 | (data_prg[5] & 1) << 7;
      data_prg[5] = data_prg[5] >> 1 | (data_tmp & 1) << 7;
    }
    data_prg[2] ^= data_prg[1];
    data_prg[3] ^= data_prg[1];
    data_prg[4] ^= data_prg[1];
    data_prg[5] ^= data_prg[1];
    instance->seed =
        (uint32_t)data_prg[5] << 24 | data_prg[4] << 16 | data_prg[3] << 8 | data_prg[2];
    uint32_t dec_prg_1 =
        (uint32_t)data_prg[7] << 24 | data_prg[6] << 16 | data_prg[5] << 8 | data_prg[4];
    uint32_t dec_prg_2 =
        (uint32_t)data_prg[3] << 24 | data_prg[2] << 16 | data_prg[1] << 8 | data_prg[0];
    instance->data_2 = (uint64_t)dec_prg_1 << 32 | dec_prg_2;
    instance->cnt = data_prg[1];

    *manufacture_name = "FAAC_SLH";
    return;
  } else {
    if (code_fix != 0x0) {
      s_temp_fix_backup = code_fix;
      instance->serial = code_fix >> 4;
      instance->btn = code_fix & 0xF;
    }

    s_faac_prog_mode = false;
  }

  uint64_t key = get_key(keystore, manufacture_from_file, manufacture_name);
  if (key) {
    // FAAC Learning
    uint64_t man = subghz_keeloq_frame_faac_learning(instance->seed, key);
    decrypt = subghz_keeloq_frame_decrypt(code_hop, man);
  }

  instance->cnt = decrypt & 0xFFFFF;
  // Backup counter in case when we need to use programming mode
  if (code_fix != 0x0) {
    s_temp_counter_backup = instance->cnt;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_faac_slh_rx_t *instance = context;

  // Reset seed leftover from previous decoded signal
  instance->state.frame.seed = 0x0;
  s_temp_fix_backup = 0x0;

  esp_err_t res = subghz_frame_write(&instance->state.frame, fields);

  uint8_t seed_data[sizeof(uint32_t)] = {0};
  for (size_t i = 0; i < sizeof(uint32_t); i++) {
    seed_data[sizeof(uint32_t) - i - 1] = (instance->state.frame.seed >> i * 8) & 0xFF;
  }
  if ((res == ESP_OK) && !subghz_fields_write_hex(fields, "Seed", seed_data, sizeof(uint32_t))) {
    res = ESP_ERR_INVALID_ARG;
  }
  instance->state.frame.seed =
      (uint32_t)seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 | seed_data[3];

  check_remote_controller(&instance->state.frame,
                          instance->keystore,
                          &instance->manufacture_name,
                          instance->manufacture_from_file->text);

  // Only carry a manufacturer forward when the file already had one. The seed is
  // cleared above, so nothing can be verified here and guessing would pin the signal
  // to the wrong entry for good.
  if ((res == ESP_OK) && !(instance->manufacture_from_file->text[0] == 0) &&
      !subghz_fields_write_string(fields, "Manufacture", instance->manufacture_from_file->text)) {
    res = ESP_ERR_INVALID_ARG;
  }

  return res;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_faac_slh_rx_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read(&instance->state.frame, fields)) {
      break;
    }
    if (instance->state.frame.data_count_bit != TIMING.frame_bits) {
      break;
    }

    uint8_t seed_data[sizeof(uint32_t)] = {0};
    for (size_t i = 0; i < sizeof(uint32_t); i++) {
      seed_data[sizeof(uint32_t) - i - 1] = (instance->state.frame.seed >> i * 8) & 0xFF;
    }
    if (!subghz_fields_read_hex(fields, "Seed", seed_data, sizeof(uint32_t))) {
      break;
    }
    bool tmp_allow_zero_seed;
    if (subghz_fields_read_bool(fields, "AllowZeroSeed", &tmp_allow_zero_seed, 1)) {
      s_allow_zero_seed = true;
    } else {
      s_allow_zero_seed = false;
    }
    instance->state.frame.seed =
        (uint32_t)seed_data[0] << 24 | seed_data[1] << 16 | seed_data[2] << 8 | seed_data[3];

    // Optional. Pins the signal to one of the FAAC SLH manufacturers; without it the
    // manufacturer is recovered from the signal. Read from the top of the file so the
    // key may sit anywhere, and rewind after so later reads still see everything.
    if (!subghz_fields_rewind(fields)) {
      break;
    }
    if (!subghz_fields_read_string(fields, "Manufacture", instance->manufacture_from_file)) {
      instance->manufacture_from_file->text[0] = 0;
    }
    if (!subghz_fields_rewind(fields)) {
      break;
    }
    res = ESP_OK;
  } while (false);

  return res;
}

/* Name the manufacturer when it is not the default one, so a Genius remote does not read as a
 * Faac one. FAAC_SLH keeps the protocol name it has always shown. */
static const char *rx_get_variant_name(void *context) {
  subghz_faac_slh_rx_t *instance = context;
  if (instance->manufacture_name && (strcmp(instance->manufacture_name, "FAAC_SLH") != 0)) {
    return instance->manufacture_name;
  }
  return instance->state.frame.protocol_name;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_faac_slh_rx_t *instance = context;
  check_remote_controller(&instance->state.frame,
                          instance->keystore,
                          &instance->manufacture_name,
                          instance->manufacture_from_file->text);
  uint32_t code_fix = instance->state.frame.data >> 32;
  uint32_t code_hop = instance->state.frame.data & 0xFFFFFFFF;

  const char *display_name = rx_get_variant_name(instance);

  if (s_faac_prog_mode == true) {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Master Remote Prog Mode\r\n"
                           "Ke:%lX%08lX\r\n"
                           "Kd:%lX%08lX\r\n"
                           "Seed:%08lX mCnt:%02X",
                           display_name,
                           instance->state.frame.data_count_bit,
                           (uint32_t)(instance->state.frame.data >> 32),
                           (uint32_t)instance->state.frame.data,
                           (uint32_t)(instance->state.frame.data_2 >> 32),
                           (uint32_t)instance->state.frame.data_2,
                           instance->state.frame.seed,
                           (uint8_t)(instance->state.frame.cnt & 0xFF));
  } else if ((s_allow_zero_seed == false) && (instance->state.frame.seed == 0x0)) {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:%lX%08lX\r\n"
                           "Fix:%08lX\r\n"
                           "Hop:%08lX    Btn:%X\r\n"
                           "Sn:%07lX Sd:Unknown",
                           display_name,
                           instance->state.frame.data_count_bit,
                           (uint32_t)(instance->state.frame.data >> 32),
                           (uint32_t)instance->state.frame.data,
                           code_fix,
                           code_hop,
                           instance->state.frame.btn,
                           instance->state.frame.serial);
  } else {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:%lX%08lX\r\n"
                           "Fix:%08lX    Cnt:%05lX\r\n"
                           "Hop:%08lX    Btn:%X\r\n"
                           "Sn:%07lX Sd:%08lX",
                           display_name,
                           instance->state.frame.data_count_bit,
                           (uint32_t)(instance->state.frame.data >> 32),
                           (uint32_t)instance->state.frame.data,
                           code_fix,
                           instance->state.frame.cnt,
                           code_hop,
                           instance->state.frame.btn,
                           instance->state.frame.serial,
                           instance->state.frame.seed);
  }
}

static void init_rx(void *context, subghz_keys_t *keys) {
  subghz_faac_slh_rx_t *instance = context;
  instance->keystore = keys;
  instance->manufacture_from_file = subghz_text_alloc();
}

static void init_tx(void *context, subghz_keys_t *keys) {
  subghz_faac_slh_tx_t *instance = context;
  instance->keystore = keys;
  instance->manufacture_from_file = subghz_text_alloc();
}

const subghz_codec_ops_t g_subghz_faac_slh = {
    .decoder_size = sizeof(subghz_faac_slh_rx_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_faac_slh_tx_t),
    .capacity = 256,
    .repeat = 3,
    .init_tx = init_tx,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
