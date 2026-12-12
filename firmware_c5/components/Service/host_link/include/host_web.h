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

#ifndef HOST_WEB_H
#define HOST_WEB_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "spi_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t host_web_start(void);
esp_err_t host_web_stop(void);
bool host_web_is_running(void);
bool host_web_wifi_command_allowed(spi_id_t command);
// Failure leaves the output untouched; contention is not a stopped server.
esp_err_t host_web_status(const spi_host_web_poll_t *poll, spi_host_web_status_t *out_status);
esp_err_t host_web_push(const uint8_t *data, uint8_t length);
esp_err_t host_web_pull(uint32_t session, uint8_t *out_data, uint8_t *out_length);

#ifdef __cplusplus
}
#endif
#endif
