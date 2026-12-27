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

#include "rfid_program.h"

#include "esp_log.h"

#define CARRIER_US          8U
#define T5577_WAIT_US       (400U * CARRIER_US)
#define T5577_START_GAP_US  (30U * CARRIER_US)
#define T5577_WRITE_GAP_US  (18U * CARRIER_US)
#define T5577_ZERO_US       (24U * CARRIER_US)
#define T5577_ONE_US        (56U * CARRIER_US)
#define T5577_PROGRAM_US    (700U * CARRIER_US)
#define T5577_WORD_BITS     32U
#define T5577_ADDRESS_BITS  3U
#define EM4305_WORDS        16U
#define EM4305_CONFIG_WORD  4U
#define EM4305_POWER_US     8000U
#define EM4305_OFF_US       (55U * CARRIER_US)
#define EM4305_ON_US        (18U * CARRIER_US)
#define EM4305_ZERO_OFF_US  (23U * CARRIER_US)
#define EM4305_ONE_US       (32U * CARRIER_US)
#define EM4305_PROGRAM_US   (1480U + 9340U)
#define EM4305_WRITE_OPCODE 2U
#define EM4305_LOGIN_OPCODE 1U
#define EM4305_OPCODE_BITS  3U
#define EM4305_ADDRESS_BITS 4U
#define DATA_BYTES          4U
#define BYTE_BITS           8U

static const char *TAG = "RFID_PROGRAM";

static bool append(rfid_program_wave_t *wave, bool level, uint32_t duration);
static bool t5577_bit(rfid_program_wave_t *wave, bool bit);
static bool t5577_word(rfid_program_wave_t *wave, uint8_t address, uint32_t data);
static bool em4305_bit(rfid_program_wave_t *wave, bool bit);
static bool em4305_field(rfid_program_wave_t *wave, uint32_t data, uint8_t width);
static bool em4305_word(rfid_program_wave_t *wave, uint8_t address, uint32_t data);
static bool em4305_start(rfid_program_wave_t *wave, uint32_t opcode);
static bool em4305_data(rfid_program_wave_t *wave, uint32_t data);
static bool valid_wave(const rfid_program_wave_t *wave);

esp_err_t rfid_program_build(const rfid_program_plan_t *plan, rfid_program_wave_t *out_wave) {
  if (out_wave == NULL)
    return ESP_ERR_INVALID_ARG;
  out_wave->count = 0;
  if (rfid_protocol_validate_plan(plan) != ESP_OK || out_wave->pulses == NULL ||
      out_wave->capacity == 0 || out_wave->capacity > RFID_PROGRAM_PULSE_MAX) {
    return ESP_ERR_INVALID_ARG;
  }
  bool is_valid = true;
  if (plan->target == RFID_PROGRAM_T5577) {
    for (uint8_t address = 1; address < plan->t5577.count && is_valid; address++) {
      is_valid = t5577_word(out_wave, address, plan->t5577.block[address]);
    }
    if (is_valid)
      is_valid = t5577_word(out_wave, 0, plan->t5577.block[0]);
  } else {
    for (uint8_t address = EM4305_CONFIG_WORD + 1U; address < EM4305_WORDS && is_valid; address++) {
      if (plan->em4305.mask & (1U << address)) {
        is_valid = em4305_word(out_wave, address, plan->em4305.word[address]);
      }
    }
    if (is_valid && (plan->em4305.mask & (1U << EM4305_CONFIG_WORD))) {
      is_valid = em4305_word(out_wave, EM4305_CONFIG_WORD, plan->em4305.word[EM4305_CONFIG_WORD]);
    }
  }
  if (!is_valid) {
    out_wave->count = 0;
    ESP_LOGD(TAG, "Program waveform exceeds caller capacity");
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

esp_err_t rfid_program_build_em4305_login(uint32_t password, rfid_program_wave_t *out_wave) {
  if (!valid_wave(out_wave))
    return ESP_ERR_INVALID_ARG;
  out_wave->count = 0;
  if (!em4305_start(out_wave, EM4305_LOGIN_OPCODE) || !em4305_data(out_wave, password)) {
    out_wave->count = 0;
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

esp_err_t rfid_program_build_em4305_write(const rfid_em4305_command_t *command,
                                          rfid_program_wave_t *out_wave) {
  if (!command || command->address >= EM4305_WORDS || !valid_wave(out_wave)) {
    return ESP_ERR_INVALID_ARG;
  }
  out_wave->count = 0;
  if (command->include_login &&
      (!em4305_start(out_wave, EM4305_LOGIN_OPCODE) || !em4305_data(out_wave, command->password))) {
    out_wave->count = 0;
    return ESP_ERR_INVALID_SIZE;
  }
  if (!em4305_word(out_wave, command->address, command->data)) {
    out_wave->count = 0;
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

static bool append(rfid_program_wave_t *wave, bool level, uint32_t duration) {
  if (wave->count == wave->capacity)
    return false;
  wave->pulses[wave->count++] = (lf_rfid_rmt_pulse_t){.level = level, .duration_us = duration};
  return true;
}
static bool t5577_bit(rfid_program_wave_t *wave, bool bit) {
  return append(wave, true, bit ? T5577_ONE_US : T5577_ZERO_US) &&
         append(wave, false, T5577_WRITE_GAP_US);
}
static bool t5577_word(rfid_program_wave_t *wave, uint8_t address, uint32_t data) {
  if (!append(wave, true, T5577_WAIT_US) || !append(wave, false, T5577_START_GAP_US) ||
      !t5577_bit(wave, true) || !t5577_bit(wave, false) || !t5577_bit(wave, false))
    return false;
  for (uint8_t bit = T5577_WORD_BITS; bit > 0; bit--) {
    if (!t5577_bit(wave, (data >> (bit - 1U)) & 1U))
      return false;
  }
  for (uint8_t bit = T5577_ADDRESS_BITS; bit > 0; bit--) {
    if (!t5577_bit(wave, (address >> (bit - 1U)) & 1U))
      return false;
  }
  return append(wave, true, T5577_PROGRAM_US + T5577_WAIT_US) &&
         append(wave, false, T5577_START_GAP_US) && t5577_bit(wave, true) && t5577_bit(wave, false);
}
static bool em4305_bit(rfid_program_wave_t *wave, bool bit) {
  if (bit)
    return append(wave, true, EM4305_ONE_US);
  return append(wave, false, EM4305_ZERO_OFF_US) && append(wave, true, EM4305_ON_US);
}
static bool em4305_field(rfid_program_wave_t *wave, uint32_t data, uint8_t width) {
  bool parity = false;
  for (uint8_t bit = 0; bit < width; bit++) {
    bool value = (data >> bit) & 1U;
    parity ^= value;
    if (!em4305_bit(wave, value))
      return false;
  }
  return em4305_bit(wave, parity);
}
static bool em4305_start(rfid_program_wave_t *wave, uint32_t opcode) {
  return append(wave, true, EM4305_POWER_US) && append(wave, false, EM4305_OFF_US) &&
         append(wave, true, EM4305_ON_US) && em4305_bit(wave, false) &&
         em4305_field(wave, opcode, EM4305_OPCODE_BITS);
}
static bool em4305_data(rfid_program_wave_t *wave, uint32_t data) {
  uint8_t columns = 0;
  for (uint8_t row = 0; row < DATA_BYTES; row++) {
    uint8_t byte = data >> (row * BYTE_BITS);
    columns ^= byte;
    if (!em4305_field(wave, byte, BYTE_BITS))
      return false;
  }
  for (uint8_t bit = 0; bit < BYTE_BITS; bit++) {
    if (!em4305_bit(wave, (columns >> bit) & 1U))
      return false;
  }
  return em4305_bit(wave, false);
}
static bool em4305_word(rfid_program_wave_t *wave, uint8_t address, uint32_t data) {
  if (!em4305_start(wave, EM4305_WRITE_OPCODE))
    return false;
  bool parity = false;
  for (uint8_t bit = 0; bit < EM4305_ADDRESS_BITS; bit++) {
    bool value = (address >> bit) & 1U;
    parity ^= value;
    if (!em4305_bit(wave, value))
      return false;
  }
  if (!em4305_bit(wave, false) || !em4305_bit(wave, false) || !em4305_bit(wave, parity))
    return false;
  return em4305_data(wave, data) && append(wave, true, EM4305_PROGRAM_US);
}
static bool valid_wave(const rfid_program_wave_t *wave) {
  return wave && wave->pulses && wave->capacity && wave->capacity <= RFID_PROGRAM_PULSE_MAX;
}
