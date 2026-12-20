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

#ifndef NETWORK_TIME_H
#define NETWORK_TIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NETWORK_TIME_STATUS_SIZE 24U
uint8_t network_time_handle(
    uint16_t command, const uint8_t *payload, uint16_t length, uint8_t *out, uint8_t *out_length);

#ifdef __cplusplus
}
#endif
#endif
