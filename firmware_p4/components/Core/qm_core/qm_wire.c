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

#include "qm_core.h"
_Static_assert(sizeof(qm_observation_t) == 120, "wire record size");
_Static_assert(sizeof(qm_wire_t) == QM_WIRE_BYTES, "wire frame size");
uint32_t qm_crc32(const void *data, size_t length) {
  const uint8_t *bytes = data;
  uint32_t crc = UINT32_MAX;
  for (size_t i = 0; i < length; i++) {
    crc ^= bytes[i];
    for (uint8_t bit = 0; bit < 8; bit++)
      crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1)));
  }
  return ~crc;
}
void qm_wire_seal(qm_wire_t *frame) {
  frame->magic = QM_WIRE_MAGIC;
  frame->version = QM_WIRE_VERSION;
  frame->bytes = QM_WIRE_BYTES;
  frame->crc = qm_crc32(frame, offsetof(qm_wire_t, crc));
}
bool qm_wire_valid(const qm_wire_t *frame) {
  return frame->magic == QM_WIRE_MAGIC && frame->version == QM_WIRE_VERSION &&
         frame->bytes == QM_WIRE_BYTES && frame->count <= QM_WIRE_RECORDS &&
         frame->crc == qm_crc32(frame, offsetof(qm_wire_t, crc));
}
