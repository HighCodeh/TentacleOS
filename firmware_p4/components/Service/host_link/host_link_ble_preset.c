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

#include "host_link_ble_preset.h"

#include <string.h>

#include "esp_log.h"

#include "connection_settings.h"
#include "led_control.h"
#include "spi_protocol.h"

#define PRESET_INFO_SIZE   38U
#define PRESET_HEADER_SIZE 7U
#define PRESET_SAVE_HEADER 3U
#define PRESET_STATUS_SIZE 6U
#define PRESET_VERSION     1U
static const char *TAG = "HOST_BLE_PRESET";
static uint32_t s_ticket;
static uint32_t s_previous_revision;

uint8_t host_ble_preset_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL)
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_HOST_BLE_PRESET_GET) {
    if (request->length != 0 || request->capacity < PRESET_INFO_SIZE)
      return SPI_STATUS_INVALID_ARG;
    tos_config_ble_t config;
    connection_settings_get_config(NULL, &config);
    if (connection_settings_validate_ble(&config) != ESP_OK)
      return SPI_STATUS_ERROR;
    size_t length = strlen(config.name);
    memset(request->out, 0, PRESET_INFO_SIZE);
    request->out[0] = PRESET_VERSION;
    request->out[1] = length;
    request->out[2] = config.max_conn;
    request->out[3] = config.advertising;
    request->out[4] = config.enabled;
    request->out[5] = CONNECTION_SETTINGS_NAME_MAX;
    request->out[6] = CONNECTION_SETTINGS_BLE_MAX_CLIENTS;
    memcpy(request->out + PRESET_HEADER_SIZE, config.name, length);
    request->out_length = PRESET_INFO_SIZE;
    return SPI_STATUS_OK;
  }
  connection_settings_status_t status;
  connection_settings_get_status(&status);
  if (request->command == SPI_ID_HOST_BLE_PRESET_STATUS) {
    if (request->payload == NULL || request->length != sizeof(s_ticket) ||
        request->capacity < PRESET_STATUS_SIZE)
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    memcpy(&ticket, request->payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket || status.kind != CONNECTION_SETTINGS_BLE ||
        (status.is_busy ? status.revision != s_previous_revision
                        : !status.has_result || status.revision != s_previous_revision + 1U))
      return SPI_STATUS_NOT_FOUND;
    memset(request->out, 0, PRESET_STATUS_SIZE);
    request->out[0] = status.is_busy;
    request->out[1] = status.is_applied;
    if (!status.is_busy)
      memcpy(request->out + 2, &status.error, sizeof(status.error));
    request->out_length = PRESET_STATUS_SIZE;
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_HOST_BLE_PRESET_SAVE)
    return SPI_STATUS_UNSUPPORTED;
  if (request->payload == NULL || request->length < PRESET_SAVE_HEADER ||
      request->capacity < sizeof(s_ticket))
    return SPI_STATUS_INVALID_ARG;
  const uint8_t *payload = request->payload;
  uint8_t length = payload[0];
  if (length == 0 || length > CONNECTION_SETTINGS_NAME_MAX || payload[1] == 0 ||
      payload[1] > CONNECTION_SETTINGS_BLE_MAX_CLIENTS || payload[2] > 1 ||
      request->length != PRESET_SAVE_HEADER + length ||
      memchr(payload + PRESET_SAVE_HEADER, 0, length) != NULL)
    return SPI_STATUS_INVALID_ARG;
  if (status.is_busy || s_ticket == UINT32_MAX)
    return SPI_STATUS_BUSY;
  tos_config_ble_t config;
  connection_settings_get_config(NULL, &config);
  memset(config.name, 0, sizeof(config.name));
  memcpy(config.name, payload + PRESET_SAVE_HEADER, length);
  config.max_conn = payload[1];
  config.advertising = payload[2] != 0;
  esp_err_t error = connection_settings_store_ble(&config);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Bluetooth preference request failed: %s", esp_err_to_name(error));
    led_signal_warning();
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  s_previous_revision = status.revision;
  ++s_ticket;
  memcpy(request->out, &s_ticket, sizeof(s_ticket));
  request->out_length = sizeof(s_ticket);
  return SPI_STATUS_OK;
}
