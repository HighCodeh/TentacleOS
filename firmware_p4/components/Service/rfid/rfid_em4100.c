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

#include "rfid_em4100.h"

#include <string.h>

#include "esp_log.h"

#define FRAME_BITS          64U
#define PREAMBLE_BITS       9U
#define DATA_ROWS           10U
#define DATA_COLUMNS        4U
#define ROW_BITS            (DATA_COLUMNS + 1U)
#define COLUMN_PARITY_START (PREAMBLE_BITS + DATA_ROWS * ROW_BITS)
#define BYTE_BITS           8U
#define NIBBLE_BITS         4U
#define NIBBLES_PER_BYTE    2U
#define SAMPLES_PER_BIT     8U
#define HALF_BIT_SAMPLES    (SAMPLES_PER_BIT / 2U)
#define HALF_BIT_MAJORITY   (HALF_BIT_SAMPLES / 2U + 1U)
#define FRAME_SAMPLES       (FRAME_BITS * SAMPLES_PER_BIT)
#define POLARITY_COUNT      2U

static const char *TAG = "RFID_EM4100";

static bool validate(const uint8_t bits[FRAME_BITS], rfid_em4100_record_t *out_record);

bool rfid_em4100_decode_samples(const uint8_t *samples,
                                size_t count,
                                rfid_em4100_record_t *out_record) {
  if (samples == NULL || out_record == NULL || count < FRAME_SAMPLES ||
      count > RFID_EM4100_MAX_SAMPLES) {
    return false;
  }

  uint8_t bits[FRAME_BITS];
  for (size_t start = 0; start <= count - FRAME_SAMPLES; start++) {
    for (uint8_t polarity = 0; polarity < POLARITY_COUNT; polarity++) {
      bool is_manchester = true;
      for (size_t bit = 0; bit < FRAME_BITS; bit++) {
        uint8_t first_high = 0;
        uint8_t second_high = 0;
        size_t base = start + bit * SAMPLES_PER_BIT;
        for (size_t sample = 0; sample < HALF_BIT_SAMPLES; sample++) {
          first_high += samples[base + sample] != 0;
          second_high += samples[base + HALF_BIT_SAMPLES + sample] != 0;
        }
        // An evenly split half-bit is ambiguous, not a logic level.
        if (first_high == HALF_BIT_SAMPLES / 2U || second_high == HALF_BIT_SAMPLES / 2U) {
          is_manchester = false;
          break;
        }
        uint8_t first = first_high >= HALF_BIT_MAJORITY;
        uint8_t second = second_high >= HALF_BIT_MAJORITY;
        if (first == second) {
          is_manchester = false;
          break;
        }
        bits[bit] = second ^ polarity;
      }
      if (is_manchester && validate(bits, out_record)) {
        out_record->inverted = polarity != 0;
        out_record->samples_used = FRAME_SAMPLES;
        ESP_LOGD(TAG, "EM4100 frame validated");
        return true;
      }
    }
  }
  return false;
}

static bool validate(const uint8_t bits[FRAME_BITS], rfid_em4100_record_t *out_record) {
  for (size_t bit = 0; bit < PREAMBLE_BITS; bit++) {
    if (bits[bit] != 1) {
      return false;
    }
  }
  if (bits[FRAME_BITS - 1U] != 0) {
    return false;
  }
  for (size_t row = 0; row < DATA_ROWS; row++) {
    uint8_t parity = 0;
    size_t base = PREAMBLE_BITS + row * ROW_BITS;
    for (size_t col = 0; col < DATA_COLUMNS; col++) {
      parity ^= bits[base + col];
    }
    if (parity != bits[base + DATA_COLUMNS]) {
      return false;
    }
  }
  for (size_t col = 0; col < DATA_COLUMNS; col++) {
    uint8_t parity = 0;
    for (size_t row = 0; row < DATA_ROWS; row++) {
      parity ^= bits[PREAMBLE_BITS + row * ROW_BITS + col];
    }
    if (parity != bits[COLUMN_PARITY_START + col]) {
      return false;
    }
  }

  memset(out_record->bytes, 0, sizeof(out_record->bytes));
  for (size_t row = 0; row < DATA_ROWS; row++) {
    uint8_t nibble = 0;
    for (size_t col = 0; col < DATA_COLUMNS; col++) {
      nibble = (uint8_t)((nibble << 1) | bits[PREAMBLE_BITS + row * ROW_BITS + col]);
    }
    if (row % NIBBLES_PER_BYTE == 0) {
      out_record->bytes[row / NIBBLES_PER_BYTE] = nibble << NIBBLE_BITS;
    } else {
      out_record->bytes[row / NIBBLES_PER_BYTE] |= nibble;
    }
  }
  out_record->id = 0;
  for (size_t byte = 0; byte < sizeof(out_record->bytes); byte++) {
    out_record->id = (out_record->id << BYTE_BITS) | out_record->bytes[byte];
  }
  return true;
}
