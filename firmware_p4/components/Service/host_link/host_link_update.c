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

#include "host_link_update.h"

#include <string.h>

#include "esp_log.h"

#include "ota_online.h"
#include "spi_protocol.h"

#define UPDATE_STATUS_HEADER  13
#define UPDATE_REQUEST_HEADER 2

static const char *TAG = "HOST_UPDATE";

static void write_u32(uint8_t *out, uint32_t value) {
  for (unsigned index = 0; index < sizeof(value); index++)
    out[index] = (uint8_t)(value >> (index * 8));
}

uint8_t host_update_handle(uint16_t command,
                           const uint8_t *payload,
                           uint16_t length,
                           uint8_t *out,
                           uint16_t capacity,
                           uint16_t *out_length) {
  if (out_length == NULL || out == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_UPDATE_STATUS) {
    if (length != 0)
      return SPI_STATUS_INVALID_ARG;
    ota_online_snapshot_t state;
    ota_online_get(&state);
    size_t version_length = strnlen(state.version, sizeof(state.version));
    size_t message_length = strnlen(state.message, sizeof(state.message));
    size_t total = UPDATE_STATUS_HEADER + version_length + message_length;
    if (total > capacity)
      return SPI_STATUS_ERROR;
    out[0] = (uint8_t)state.state;
    out[1] = (state.is_busy ? 1 : 0) | (state.is_local_http ? 2 : 0) | (state.is_migration ? 4 : 0);
    out[2] = state.percent;
    write_u32(out + 3, state.received);
    write_u32(out + 7, state.total);
    out[11] = (uint8_t)version_length;
    out[12] = (uint8_t)message_length;
    memcpy(out + UPDATE_STATUS_HEADER, state.version, version_length);
    memcpy(out + UPDATE_STATUS_HEADER + version_length, state.message, message_length);
    *out_length = (uint16_t)total;
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_UPDATE_CANCEL) {
    if (length != 0)
      return SPI_STATUS_INVALID_ARG;
    ota_online_cancel();
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_UPDATE_START || length <= UPDATE_REQUEST_HEADER ||
      length - UPDATE_REQUEST_HEADER >= OTA_ONLINE_URL_SIZE || payload[0] > OTA_ONLINE_INSTALL ||
      payload[1] > 1 ||
      memchr(payload + UPDATE_REQUEST_HEADER, 0, length - UPDATE_REQUEST_HEADER) != NULL)
    return SPI_STATUS_INVALID_ARG;
  char server[OTA_ONLINE_URL_SIZE];
  memcpy(server, payload + UPDATE_REQUEST_HEADER, length - UPDATE_REQUEST_HEADER);
  server[length - UPDATE_REQUEST_HEADER] = '\0';
  esp_err_t error = ota_online_start((ota_online_action_t)payload[0], server, payload[1] != 0);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Update request rejected: %s", esp_err_to_name(error));
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  return SPI_STATUS_OK;
}
