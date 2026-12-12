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

#include "host_link_i2c_scan.h"

#include <string.h>

#include "esp_log.h"
#include "i2c_init.h"
#include "spi_protocol.h"

#define SCAN_FIRST_ADDRESS  0x08U
#define SCAN_LAST_ADDRESS   0x77U
#define SCAN_BATCH_SIZE     4U
#define SCAN_TIMEOUT_MS     20
#define SCAN_REQUEST_BYTES  2U
#define SCAN_HEADER_BYTES   3U
#define SCAN_RESPONSE_BYTES (SCAN_HEADER_BYTES + SCAN_BATCH_SIZE * sizeof(int32_t))

static const char *TAG = "HOST_I2C_SCAN";

uint8_t host_i2c_scan_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command != SPI_ID_HOST_I2C_SCAN)
    return SPI_STATUS_UNSUPPORTED;
  if (payload == NULL || length != SCAN_REQUEST_BYTES || out == NULL ||
      capacity < SCAN_RESPONSE_BYTES)
    return SPI_STATUS_INVALID_ARG;
  uint8_t first = payload[0], count = payload[1];
  if (first < SCAN_FIRST_ADDRESS || first > SCAN_LAST_ADDRESS || count == 0 ||
      count > SCAN_BATCH_SIZE || first + count - 1U > SCAN_LAST_ADDRESS)
    return SPI_STATUS_INVALID_ARG;
  i2c_master_bus_handle_t bus = i2c_get_bus();
  if (bus == NULL) {
    ESP_LOGW(TAG, "Board I2C bus unavailable");
    return SPI_STATUS_ERROR;
  }
  memset(out, 0, SCAN_RESPONSE_BYTES);
  out[0] = 1;
  out[1] = first;
  out[2] = count;
  for (uint8_t index = 0; index < count; ++index) {
    int32_t error = i2c_master_probe(bus, first + index, SCAN_TIMEOUT_MS);
    memcpy(out + SCAN_HEADER_BYTES + index * sizeof(error), &error, sizeof(error));
  }
  *out_length = SCAN_RESPONSE_BYTES;
  return SPI_STATUS_OK;
}
