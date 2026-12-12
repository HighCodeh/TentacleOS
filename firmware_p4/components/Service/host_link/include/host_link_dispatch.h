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

#ifndef HOST_LINK_DISPATCH_H
#define HOST_LINK_DISPATCH_H

#define HOST_LINK_MAX_HANDLERS     64U
#define HOST_LINK_DYNAMIC_HANDLERS 8U

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/** @brief Handles one host-link command range. Returns spi_status_t. */
typedef uint8_t (*host_link_handler_fn)(uint16_t cmd,
                                        const uint8_t *payload,
                                        uint16_t plen,
                                        uint8_t *out,
                                        uint16_t out_cap,
                                        uint16_t *out_len);

/**
 * @brief One entry in the host-link dispatch table.
 *
 * A command matches when its category equals @ref category and its op falls in
 * [op_min, op_max]. Use op_min=0x00, op_max=0xFF to claim a whole category, or
 * op_min==op_max for a single op. Commands that match no entry relay to the C5.
 */
typedef struct host_link_handler {
  uint8_t category;            ///< SPI_CAT_*, matched on (cmd >> 8)
  uint8_t op_min;              ///< inclusive op range within the category
  uint8_t op_max;              ///< 0x00..0xFF spans the whole category
  uint16_t out_cap;            ///< response bytes this handler may write
  host_link_handler_fn handle; ///< handler; returns spi_status_t
  const char *name;            ///< short label for logs
} host_link_handler_t;

/**
 * @brief Register a handler. Rejects overlapping ranges, oversized responses,
 *        retiring entries and a full table. Safe to call at runtime.
 */
esp_err_t host_link_register(const host_link_handler_t *h);

/**
 * @brief Disable the handler and wait until all its callbacks have returned.
 *
 * On ESP_OK the caller may free the handler's code and data. Concurrent removals
 * share the same retirement. A callback removing itself (including a nested
 * caller) returns ESP_ERR_INVALID_STATE without changing registration. Callbacks
 * must return promptly and must not wait for the app task that is stopping them.
 */
esp_err_t host_link_unregister(uint8_t category, uint8_t op_min);

typedef struct {
  uint16_t command;
  const uint8_t *payload;
  uint16_t length;
  uint8_t *out;
  uint16_t capacity;
  uint16_t out_length;
  uint8_t status;
} host_link_dispatch_request_t;

/**
 * @brief Claim, invoke and release a matching callback without exposing its pointer.
 * @return true if matched (including a rejected request), false if unhandled.
 * The callback receives at most capacity bytes of response space. Invalid
 * pointers or a response exceeding that capacity produce an error response.
 */
bool host_link_dispatch_invoke(host_link_dispatch_request_t *request);

#ifdef __cplusplus
}
#endif

#endif // HOST_LINK_DISPATCH_H
