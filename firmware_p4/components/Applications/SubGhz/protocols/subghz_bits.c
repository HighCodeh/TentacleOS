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
// Upstream 4670a4cbe84a, lib/subghz/blocks and lib/toolbox.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and codecs/LICENSE.

#include "subghz_bits.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_BITS";

void subghz_bits_add_bit(subghz_parser_t *decoder, uint8_t bit) {
  decoder->bits = decoder->bits << 1 | bit;
  decoder->bit_count++;
}

uint64_t subghz_bits_reverse_key(uint64_t key, uint8_t bit_count) {
  uint64_t reverse_key = 0;
  for (uint8_t i = 0; i < bit_count; i++) {
    reverse_key = reverse_key << 1 | SUBGHZ_BIT(key, i);
  }
  return reverse_key;
}

uint8_t subghz_bits_get_parity(uint64_t key, uint8_t bit_count) {
  uint8_t parity = 0;
  for (uint8_t i = 0; i < bit_count; i++) {
    parity += SUBGHZ_BIT(key, i);
  }
  return parity & 0x01;
}

uint8_t subghz_bits_crc8(uint8_t const message[], size_t size, uint8_t polynomial, uint8_t init) {
  uint8_t remainder = init;

  for (size_t byte = 0; byte < size; ++byte) {
    remainder ^= message[byte];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      if (remainder & 0x80) {
        remainder = (remainder << 1) ^ polynomial;
      } else {
        remainder = (remainder << 1);
      }
    }
  }
  return remainder;
}

uint8_t subghz_bits_crc8le(uint8_t const message[], size_t size, uint8_t polynomial, uint8_t init) {
  uint8_t remainder = subghz_bits_reverse_key(init, 8);
  polynomial = subghz_bits_reverse_key(polynomial, 8);

  for (size_t byte = 0; byte < size; ++byte) {
    remainder ^= message[byte];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      if (remainder & 1) {
        remainder = (remainder >> 1) ^ polynomial;
      } else {
        remainder = (remainder >> 1);
      }
    }
  }
  return remainder;
}

uint8_t subghz_bits_xor_bytes(uint8_t const message[], size_t size) {
  uint8_t result = 0;
  for (size_t i = 0; i < size; ++i) {
    result ^= message[i];
  }
  return result;
}

void subghz_bits_set_bit_array(bool bit_value,
                               uint8_t data_array[],
                               size_t set_index_bit,
                               size_t max_size_array) {
  SUBGHZ_REQUIRE(set_index_bit < max_size_array * 8);
  SUBGHZ_WRITE_BIT(data_array[set_index_bit >> 3], 7 - (set_index_bit & 0x7), bit_value);
}

bool subghz_bits_get_bit_array(uint8_t data_array[], size_t read_index_bit) {
  return SUBGHZ_BIT(data_array[read_index_bit >> 3], 7 - (read_index_bit & 0x7));
}

size_t subghz_bits_pack(uint8_t data_array[],
                        size_t count_bit_data_array,
                        subghz_waveform_t *wave,
                        uint32_t duration_bit) {
  size_t size_upload = 0;
  uint32_t duration = duration_bit;
  size_t index_bit = 0;

  bool last_bit = subghz_bits_get_bit_array(data_array, index_bit++);
  for (size_t i = 1; i < count_bit_data_array; i++) {
    if (last_bit == subghz_bits_get_bit_array(data_array, index_bit)) {
      duration += duration_bit;
    } else {
      if (size_upload >= wave->size_upload) {
        subghz_workspace_fault();
      }
      wave->upload[size_upload++] =
          subghz_pulse_make(subghz_bits_get_bit_array(data_array, index_bit - 1), duration);
      last_bit = !last_bit;
      duration = duration_bit;
    }
    index_bit++;
  }
  if (size_upload >= wave->size_upload) {
    subghz_workspace_fault();
  }
  wave->upload[size_upload++] =
      subghz_pulse_make(subghz_bits_get_bit_array(data_array, index_bit - 1), duration);
  return size_upload;
}

static const uint8_t transitions[] = {0b00000001, 0b10010001, 0b10011011, 0b11111011};
static const subghz_manchester_state_t manchester_reset_state = SUBGHZ_MANCHESTER_STATE_MID1;

bool subghz_manchester_advance(subghz_manchester_state_t state,
                               subghz_manchester_event_t event,
                               subghz_manchester_state_t *next_state,
                               bool *data) {
  bool result = false;
  subghz_manchester_state_t new_state;

  if (event == SUBGHZ_MANCHESTER_EVENT_RESET) {
    new_state = manchester_reset_state;
  } else {
    new_state = transitions[state] >> event & 0x3;
    if (new_state == state) {
      new_state = manchester_reset_state;
    } else {
      if (new_state == SUBGHZ_MANCHESTER_STATE_MID0) {
        if (data)
          *data = false;
        result = true;
      } else if (new_state == SUBGHZ_MANCHESTER_STATE_MID1) {
        if (data)
          *data = true;
        result = true;
      }
    }
  }

  *next_state = new_state;
  return result;
}

void subghz_manchester_encoder_reset(subghz_manchester_encoder_state_t *state) {
  SUBGHZ_REQUIRE(state);
  state->phase = 0;
}

bool subghz_manchester_encoder_advance(subghz_manchester_encoder_state_t *state,
                                       const bool curr_bit,
                                       subghz_manchester_encoder_result_t *result) {
  SUBGHZ_REQUIRE(state);
  SUBGHZ_REQUIRE(result);

  bool advance = false;
  switch (state->phase) {
    case 0:
      state->previous_bit = curr_bit;
      if (state->previous_bit) {
        *result = SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_LOW;
      } else {
        *result = SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_HIGH;
      }
      state->phase = 1;
      advance = true;
      break;
    case 1:
      *result = (state->previous_bit << 1) + curr_bit;
      if (curr_bit == state->previous_bit) {
        state->phase = 2;
      } else {
        state->previous_bit = curr_bit;
        advance = true;
      }
      break;
    case 2:
      if (curr_bit) {
        *result = SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_LOW;
      } else {
        *result = SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_HIGH;
      }
      state->previous_bit = curr_bit;
      state->phase = 1;
      advance = true;
      break;
    default:
      subghz_workspace_fault();
      break;
  }
  return advance;
}

subghz_manchester_encoder_result_t
subghz_manchester_encoder_finish(subghz_manchester_encoder_state_t *state) {
  SUBGHZ_REQUIRE(state);

  state->phase = 0;

  return (state->previous_bit << 1) + state->previous_bit;
}
