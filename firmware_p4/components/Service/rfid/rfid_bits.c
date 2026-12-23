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

#include "protocols/rfid_bits.h"

#include <assert.h>
#include "esp_log.h"

#define BYTE_BITS   8U
#define BYTE_MASK   7U
#define NIBBLE_BITS 4U
#define NIBBLE_MASK 15U
#define WORD_BITS   32U
#define WIDE_BITS   64U

static const char *TAG = "RFID_BITS";
static uint16_t
crc(const uint8_t *data, size_t count, rfid_bits_crc_config_t config, uint8_t width);

void rfid_bits_push_bit(uint8_t *data, size_t bytes, bool bit) {
  while (bytes != 0) {
    bytes--;
    bool next = (data[bytes] >> BYTE_MASK) != 0;
    data[bytes] = (uint8_t)((data[bytes] << 1) | bit);
    bit = next;
  }
}
void rfid_bits_set_bit(uint8_t *data, size_t position, bool bit) {
  uint8_t mask = 1U << (BYTE_MASK - position % BYTE_BITS);
  data[position / BYTE_BITS] = (data[position / BYTE_BITS] & ~mask) | (bit ? mask : 0);
}
bool rfid_bits_get_bit(const uint8_t *data, size_t position) {
  return (data[position / BYTE_BITS] >> (BYTE_MASK - position % BYTE_BITS)) & 1U;
}
void rfid_bits_set_bits(uint8_t *data, size_t position, uint8_t value, uint8_t width) {
  assert(width <= BYTE_BITS);
  for (uint8_t i = 0; i < width; i++) {
    rfid_bits_set_bit(data, position + i, (value >> (width - i - 1U)) & 1U);
  }
}
uint64_t rfid_bits_get_bits_64(const uint8_t *data, size_t position, uint8_t width) {
  assert(width <= WIDE_BITS);
  uint64_t value = 0;
  for (uint8_t i = 0; i < width; i++) {
    value = (value << 1) | rfid_bits_get_bit(data, position + i);
  }
  return value;
}
uint32_t rfid_bits_get_bits_32(const uint8_t *data, size_t position, uint8_t width) {
  assert(width <= WORD_BITS);
  return rfid_bits_get_bits_64(data, position, width);
}
uint16_t rfid_bits_get_bits_16(const uint8_t *data, size_t position, uint8_t width) {
  assert(width <= sizeof(uint16_t) * BYTE_BITS);
  return rfid_bits_get_bits_64(data, position, width);
}
uint8_t rfid_bits_get_bits(const uint8_t *data, size_t position, uint8_t width) {
  assert(width <= BYTE_BITS);
  return rfid_bits_get_bits_64(data, position, width);
}
void rfid_bits_copy(uint8_t *target,
                    size_t position,
                    const uint8_t *source,
                    rfid_bits_span_t span) {
  for (size_t i = 0; i < span.count; i++) {
    rfid_bits_set_bit(target, position + i, rfid_bits_get_bit(source, span.offset + i));
  }
}
bool rfid_bits_test_parity_32(uint32_t value, rfid_parity_t parity) {
  bool odd = false;
  while (value != 0) {
    odd ^= value & 1U;
    value >>= 1;
  }
  return odd != (parity == RFID_PARITY_ODD);
}
bool rfid_bits_test_parity(const uint8_t *data,
                           rfid_bits_span_t span,
                           rfid_parity_t parity,
                           uint8_t group) {
  assert(group != 0 && group <= WORD_BITS && span.count % group == 0);
  bool is_marker = parity == RFID_MARKER_ZERO || parity == RFID_MARKER_ONE;
  for (size_t i = 0; i < span.count; i += group) {
    if (is_marker) {
      if (rfid_bits_get_bit(data, span.offset + i + group - 1U) != (parity == RFID_MARKER_ONE)) {
        return false;
      }
    } else if (rfid_bits_test_parity_32(rfid_bits_get_bits_32(data, span.offset + i, group),
                                        parity)) {
      return true;
    }
  }
  return is_marker;
}
size_t
rfid_bits_add_parity(const uint8_t *source, uint8_t *target, rfid_bits_parity_layout_t layout) {
  assert(layout.group_bits > 1 && layout.group_bits <= WORD_BITS);
  size_t written = 0;
  for (size_t start = 0; start < layout.source_count; start += layout.group_bits - 1U) {
    bool odd = false;
    for (uint8_t bit = 0; bit < layout.group_bits - 1U; bit++) {
      bool value = rfid_bits_get_bit(source, layout.source_offset + start + bit);
      rfid_bits_set_bit(target, layout.target_offset + written++, value);
      odd ^= value;
    }
    bool parity = odd ^ (layout.parity == RFID_PARITY_ODD);
    if (layout.parity == RFID_MARKER_ZERO || layout.parity == RFID_MARKER_ONE) {
      parity = layout.parity == RFID_MARKER_ONE;
    }
    rfid_bits_set_bit(target, layout.target_offset + written++, parity);
  }
  return written;
}
size_t
rfid_bits_remove_bit_every_nth(uint8_t *data, size_t position, uint8_t count, uint8_t group) {
  assert(group > 1);
  size_t written = 0;
  for (uint8_t bit = 0; bit < count; bit++) {
    if ((bit + 1U) % group != 0) {
      rfid_bits_set_bit(data, position + written++, rfid_bits_get_bit(data, position + bit));
    }
  }
  return written;
}
void rfid_bits_reverse_bits(uint8_t *data, size_t position, uint8_t width) {
  for (uint8_t i = 0; i < width / 2U; i++) {
    bool bit = rfid_bits_get_bit(data, position + i);
    size_t other = position + width - i - 1U;
    rfid_bits_set_bit(data, position + i, rfid_bits_get_bit(data, other));
    rfid_bits_set_bit(data, other, bit);
  }
}
uint8_t rfid_bits_reverse_8_fast(uint8_t value) {
  uint8_t result = 0;
  for (uint8_t i = 0; i < BYTE_BITS; i++) {
    result = (result << 1) | (value & 1U);
    value >>= 1;
  }
  return result;
}
uint16_t rfid_bits_crc8(const uint8_t *data, size_t count, rfid_bits_crc_config_t config) {
  return crc(data, count, config, BYTE_BITS);
}
uint16_t rfid_bits_crc16(const uint8_t *data, size_t count, rfid_bits_crc_config_t config) {
  return crc(data, count, config, sizeof(uint16_t) * BYTE_BITS);
}
void rfid_bits_num_to_bytes_be(uint64_t value, uint8_t count, uint8_t *target) {
  assert(count <= sizeof(value));
  while (count != 0) {
    target[--count] = value;
    value >>= BYTE_BITS;
  }
}
uint64_t rfid_bits_bytes_to_num_be(const uint8_t *source, uint8_t count) {
  assert(count <= sizeof(uint64_t));
  uint64_t value = 0;
  for (uint8_t i = 0; i < count; i++) {
    value = (value << BYTE_BITS) | source[i];
  }
  return value;
}
bool rfid_bits_parse_hex(const char *source, uint8_t *target, size_t count) {
  for (size_t i = 0; i < count * 2U; i++) {
    uint8_t c = source[i];
    uint8_t value;
    if (c >= '0' && c <= '9')
      value = c - '0';
    else if (c >= 'A' && c <= 'F')
      value = c - 'A' + 10U;
    else if (c >= 'a' && c <= 'f')
      value = c - 'a' + 10U;
    else {
      ESP_LOGD(TAG, "Invalid hex character");
      return false;
    }
    if (i % 2U == 0)
      target[i / 2U] = value << NIBBLE_BITS;
    else
      target[i / 2U] |= value;
  }
  return true;
}
void rfid_bits_print_hex(const uint8_t *source, char *target, size_t count) {
  static const char HEX[] = "0123456789ABCDEF";
  for (size_t i = 0; i < count; i++) {
    uint8_t byte = source[i / 2U];
    target[i] = HEX[(i % 2U == 0 ? byte >> NIBBLE_BITS : byte) & NIBBLE_MASK];
  }
}
static uint16_t
crc(const uint8_t *data, size_t count, rfid_bits_crc_config_t config, uint8_t width) {
  uint16_t value = config.initial;
  uint16_t high = UINT16_C(1) << (width - 1U);
  for (size_t i = 0; i < count; i++) {
    uint8_t byte = config.reflect_input ? rfid_bits_reverse_8_fast(data[i]) : data[i];
    value ^= (uint16_t)byte << (width - BYTE_BITS);
    for (uint8_t bit = 0; bit < BYTE_BITS; bit++) {
      value = (value << 1) ^ ((value & high) != 0 ? config.polynomial : 0);
    }
  }
  if (config.reflect_output) {
    uint16_t reversed = 0;
    for (uint8_t bit = 0; bit < width; bit++) {
      reversed = (reversed << 1) | (value & 1U);
      value >>= 1;
    }
    value = reversed;
  }
  return (value ^ config.xor_out) & (width == BYTE_BITS ? UINT8_MAX : UINT16_MAX);
}
