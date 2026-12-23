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

#ifndef RFID_BITS_H
#define RFID_BITS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { RFID_PARITY_EVEN, RFID_PARITY_ODD, RFID_MARKER_ZERO, RFID_MARKER_ONE } rfid_parity_t;
typedef struct {
  size_t offset;
  size_t count;
} rfid_bits_span_t;
typedef struct {
  size_t source_offset, target_offset, source_count;
  uint8_t group_bits;
  rfid_parity_t parity;
} rfid_bits_parity_layout_t;
typedef struct {
  uint16_t polynomial, initial, xor_out;
  bool reflect_input, reflect_output;
} rfid_bits_crc_config_t;

#define rfid_bits_increment_index(index, count) ((index) = ((index) + 1U) % (count))
#define rfid_bits_bit_is_not_set(value, index)  (((value) & (UINT32_C(1) << (index))) == 0)
void rfid_bits_push_bit(uint8_t *data, size_t bytes, bool bit);
void rfid_bits_set_bit(uint8_t *data, size_t position, bool bit);
bool rfid_bits_get_bit(const uint8_t *data, size_t position);
void rfid_bits_set_bits(uint8_t *data, size_t position, uint8_t value, uint8_t width);
uint64_t rfid_bits_get_bits_64(const uint8_t *data, size_t position, uint8_t width);
uint32_t rfid_bits_get_bits_32(const uint8_t *data, size_t position, uint8_t width);
uint16_t rfid_bits_get_bits_16(const uint8_t *data, size_t position, uint8_t width);
uint8_t rfid_bits_get_bits(const uint8_t *data, size_t position, uint8_t width);
void rfid_bits_copy(uint8_t *target, size_t position, const uint8_t *source, rfid_bits_span_t span);
bool rfid_bits_test_parity_32(uint32_t value, rfid_parity_t parity);
bool rfid_bits_test_parity(const uint8_t *data,
                           rfid_bits_span_t span,
                           rfid_parity_t parity,
                           uint8_t group);
size_t
rfid_bits_add_parity(const uint8_t *source, uint8_t *target, rfid_bits_parity_layout_t layout);
size_t rfid_bits_remove_bit_every_nth(uint8_t *data, size_t position, uint8_t count, uint8_t group);
void rfid_bits_reverse_bits(uint8_t *data, size_t position, uint8_t width);
uint8_t rfid_bits_reverse_8_fast(uint8_t value);
uint16_t rfid_bits_crc8(const uint8_t *data, size_t count, rfid_bits_crc_config_t config);
uint16_t rfid_bits_crc16(const uint8_t *data, size_t count, rfid_bits_crc_config_t config);
void rfid_bits_num_to_bytes_be(uint64_t value, uint8_t count, uint8_t *target);
uint64_t rfid_bits_bytes_to_num_be(const uint8_t *source, uint8_t count);
bool rfid_bits_parse_hex(const char *source, uint8_t *target, size_t count);
void rfid_bits_print_hex(const uint8_t *source, char *target, size_t count);
#endif
