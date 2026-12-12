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

#include "host_link_identity.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"

#include "spi_protocol.h"

#define IDENTITY_BYTES          43U
#define IDENTITY_VERSION        1U
#define IDENTITY_MAC_OFFSET     1U
#define IDENTITY_UPTIME_OFFSET  7U
#define IDENTITY_MODEL_OFFSET   11U
#define IDENTITY_MODEL_BYTES    32U
#define MICROSECONDS_PER_SECOND 1000000LL

static const char *TAG = "HOST_IDENTITY";

uint8_t host_identity_handle(uint16_t command,
                             const uint8_t *payload,
                             uint16_t length,
                             uint8_t *out,
                             uint16_t capacity,
                             uint16_t *out_length) {
  (void)payload;
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command != SPI_ID_HOST_IDENTITY)
    return SPI_STATUS_UNSUPPORTED;
  if (out == NULL || length != 0 || capacity < IDENTITY_BYTES)
    return SPI_STATUS_INVALID_ARG;
  memset(out, 0, IDENTITY_BYTES);
  if (esp_efuse_mac_get_default(out + IDENTITY_MAC_OFFSET) != ESP_OK) {
    ESP_LOGW(TAG, "Device identity unavailable");
    return SPI_STATUS_ERROR;
  }
  out[0] = IDENTITY_VERSION;
  uint32_t uptime = (uint32_t)(esp_timer_get_time() / MICROSECONDS_PER_SECOND);
  memcpy(out + IDENTITY_UPTIME_OFFSET, &uptime, sizeof(uptime));
  snprintf((char *)out + IDENTITY_MODEL_OFFSET, IDENTITY_MODEL_BYTES, "%s", "HighBoy V2");
  *out_length = IDENTITY_BYTES;
  return SPI_STATUS_OK;
}
