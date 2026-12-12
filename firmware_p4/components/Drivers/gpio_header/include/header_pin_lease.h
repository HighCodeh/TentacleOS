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

#ifndef HEADER_PIN_LEASE_H
#define HEADER_PIN_LEASE_H
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Exclusive GPIO12 ownership. Release only after peripheral/pad cleanup. */
esp_err_t header_pin_lease_acquire(uint32_t *out_token);
esp_err_t header_pin_lease_release(uint32_t token);
#ifdef __cplusplus
}
#endif
#endif
