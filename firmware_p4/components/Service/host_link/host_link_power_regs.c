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

#include "host_link_power_regs.h"

#include <string.h>
#include "esp_log.h"
#include "bq25896.h"
#include "spi_protocol.h"

#define POWER_REGS_VERSION      1U
#define POWER_REGS_ERROR_OFFSET 1U
#define POWER_REGS_COUNT_OFFSET 5U
#define POWER_REGS_HEADER_BYTES 6U
#define POWER_REGS_BYTES        (POWER_REGS_HEADER_BYTES + BQ25896_REGISTER_COUNT)

static const char *TAG = "HOST_POWER_REGS";

uint8_t host_power_regs_handle(uint16_t command,
                               const uint8_t *payload,
                               uint16_t length,
                               uint8_t *out,
                               uint16_t capacity,
                               uint16_t *out_length) {
  (void)payload;
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command != SPI_ID_HOST_POWER_REGISTERS)
    return SPI_STATUS_UNSUPPORTED;
  if (out == NULL || length != 0 || capacity < POWER_REGS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  uint8_t registers[BQ25896_REGISTER_COUNT] = {0};
  int32_t error = bq25896_dump_registers(registers);
  memset(out, 0, POWER_REGS_BYTES);
  out[0] = POWER_REGS_VERSION;
  memcpy(out + POWER_REGS_ERROR_OFFSET, &error, sizeof(error));
  if (error == ESP_OK) {
    out[POWER_REGS_COUNT_OFFSET] = BQ25896_REGISTER_COUNT;
    memcpy(out + POWER_REGS_HEADER_BYTES, registers, sizeof(registers));
  } else {
    ESP_LOGW(TAG, "Charger registers unavailable: %s", esp_err_to_name(error));
  }
  *out_length = POWER_REGS_BYTES;
  return SPI_STATUS_OK;
}
