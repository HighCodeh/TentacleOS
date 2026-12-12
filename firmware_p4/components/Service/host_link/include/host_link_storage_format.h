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

#ifndef HOST_LINK_STORAGE_FORMAT_H
#define HOST_LINK_STORAGE_FORMAT_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
bool host_storage_format_is_active(void);
void host_storage_format_stop(void);
uint8_t host_storage_format_handle(uint16_t command,
                                   const uint8_t *payload,
                                   uint16_t length,
                                   uint8_t *out,
                                   uint16_t capacity,
                                   uint16_t *out_length);
#ifdef __cplusplus
}
#endif
#endif
