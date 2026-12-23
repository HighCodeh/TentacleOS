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

#ifndef RFID_READER_H
#define RFID_READER_H

#include <stdint.h>

#include "esp_err.h"

#include "rfid_em4100.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Caller owns the LF field. This synchronous read does not start or stop hardware. */
esp_err_t rfid_reader_read_em4100(uint32_t timeout_ms, rfid_em4100_record_t *out_record);

#ifdef __cplusplus
}
#endif

#endif
