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

#ifndef RFID_EM4100_H
#define RFID_EM4100_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_EM4100_ID_BYTES    5U
#define RFID_EM4100_MAX_SAMPLES 4096U

typedef struct {
  uint8_t bytes[RFID_EM4100_ID_BYTES];
  uint64_t id;
  bool inverted;
  uint16_t samples_used;
} rfid_em4100_record_t;

/* Input levels are sampled every 64 us; no hardware or allocation occurs here. */
bool rfid_em4100_decode_samples(const uint8_t *samples,
                                size_t count,
                                rfid_em4100_record_t *out_record);

#ifdef __cplusplus
}
#endif
#endif
