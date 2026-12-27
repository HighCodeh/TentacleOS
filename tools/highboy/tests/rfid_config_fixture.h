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

#ifndef RFID_CONFIG_FIXTURE_H
#define RFID_CONFIG_FIXTURE_H

#include <assert.h>
#include <stdint.h>

#include "lf_rfid_rmt.h"

/* Synthetic, non-identifying configuration replies following EM4205/4305 table 12. */
static size_t config_response(lf_rfid_rmt_pulse_t *out, unsigned rate, bool biphase,
                              uint32_t config, int flip, bool invert, bool skip_first) {
  bool bits[53] = {0, 0, 0, 0, 1, 0, 1, 0};
  for (unsigned i = 0; i < 32; i++) {
    bool b = (config >> i) & 1U;
    unsigned row = i / 8;
    unsigned column = i % 8;
    bits[8 + row * 9 + column] = b;
    bits[8 + row * 9 + 8] ^= b;
    bits[44 + column] ^= b;
  }
  if (flip >= 0) {
    assert(flip < 53);
    bits[flip] = !bits[flip];
  }
  bool previous = true;
  size_t n = 0;
  for (unsigned bit = 0; bit < 53; bit++) {
    bool first = biphase ? !previous : bits[bit];
    bool second = biphase ? (bits[bit] ? first : !first) : !first;
    for (unsigned part = 0; part < 2; part++) {
      if (skip_first && !part && !bit) continue;
      bool level = (part ? second : first) ^ invert;
      if (!n || out[n - 1].level != level) {
        out[n++] = (lf_rfid_rmt_pulse_t){.level = level};
      }
      out[n - 1].duration_us += 4U * rate;
    }
    previous = second;
  }
  return n;
}

#endif
