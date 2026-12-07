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

#ifndef OTA_MIGRATION_RPC_H
#define OTA_MIGRATION_RPC_H
#include <stdbool.h>
#include "spi_protocol.h"
#ifdef __cplusplus
extern "C" {
#endif
bool ota_migration_rpc_is_active(void);
uint8_t ota_migration_rpc_dispatch(
    spi_id_t command, const uint8_t *data, uint8_t length, uint8_t *out_data, uint8_t *out_length);
#ifdef __cplusplus
}
#endif
#endif
