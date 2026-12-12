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

#include "host_link_hotspot.h"

#include <string.h>

#include "esp_log.h"
#include "connection_settings.h"
#include "led_control.h"
#include "spi_protocol.h"

#define HOTSPOT_INFO_BYTES       53U
#define HOTSPOT_SAVE_HEADER      5U
#define HOTSPOT_STATUS_BYTES     6U
#define HOTSPOT_SSID_MAX         32U
#define HOTSPOT_IP_MAX           15U
#define HOTSPOT_IP_PARTS         4U
#define HOTSPOT_IP_OCTET_MAX     255U
#define HOTSPOT_IP_DIGITS_MAX    3U
#define HOTSPOT_PASSWORD_KEEP    0U
#define HOTSPOT_PASSWORD_REPLACE 1U
#define HOTSPOT_PASSWORD_OPEN    2U
static const char *TAG = "HOST_HOTSPOT";
static uint32_t s_ticket;
static uint32_t s_previous_revision;

static bool valid_ip(const uint8_t *text, size_t length) {
  unsigned parts = 0, value = 0, digits = 0;
  for (size_t i = 0; i <= length; ++i) {
    if (i == length || text[i] == '.') {
      if (digits == 0 || value > HOTSPOT_IP_OCTET_MAX)
        return false;
      ++parts;
      digits = 0;
      value = 0;
    } else {
      if (text[i] < '0' || text[i] > '9' || ++digits > HOTSPOT_IP_DIGITS_MAX)
        return false;
      value = value * 10U + text[i] - '0';
    }
  }
  return parts == HOTSPOT_IP_PARTS;
}

uint8_t host_hotspot_handle(uint16_t command,
                            const uint8_t *payload,
                            uint16_t length,
                            uint8_t *out,
                            uint16_t capacity,
                            uint16_t *out_length) {
  *out_length = 0;
  if (command == SPI_ID_HOST_HOTSPOT_GET) {
    if (length != 0 || capacity < HOTSPOT_INFO_BYTES)
      return SPI_STATUS_INVALID_ARG;
    tos_config_wifi_t config;
    connection_settings_get_config(&config, NULL);
    size_t name_length = strnlen(config.ap.ssid, sizeof(config.ap.ssid));
    size_t ip_length = strnlen(config.ap.ip_addr, sizeof(config.ap.ip_addr));
    if (name_length > HOTSPOT_SSID_MAX || ip_length > HOTSPOT_IP_MAX) {
      memset(&config, 0, sizeof(config));
      return SPI_STATUS_ERROR;
    }
    memset(out, 0, HOTSPOT_INFO_BYTES);
    out[0] = 1;
    out[1] = name_length;
    out[2] = config.ap.max_conn;
    out[3] = config.ap.password[0] != 0;
    out[4] = config.enabled;
    memcpy(out + 5, config.ap.ip_addr, ip_length);
    memcpy(out + 21, config.ap.ssid, name_length);
    *out_length = HOTSPOT_INFO_BYTES;
    memset(&config, 0, sizeof(config));
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_HOTSPOT_STATUS) {
    if (payload == NULL || length != sizeof(s_ticket) || capacity < HOTSPOT_STATUS_BYTES)
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_NOT_FOUND;
    connection_settings_status_t status;
    connection_settings_get_status(&status);
    if (status.kind != CONNECTION_SETTINGS_WIFI ||
        (status.is_busy ? status.revision != s_previous_revision
                        : !status.has_result || status.revision != s_previous_revision + 1U))
      return SPI_STATUS_NOT_FOUND;
    memset(out, 0, HOTSPOT_STATUS_BYTES);
    out[0] = status.is_busy;
    out[1] = status.is_applied;
    if (!status.is_busy)
      memcpy(out + 2, &status.error, sizeof(status.error));
    *out_length = HOTSPOT_STATUS_BYTES;
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_HOTSPOT_SAVE)
    return SPI_STATUS_UNSUPPORTED;
  if (payload == NULL || length < HOTSPOT_SAVE_HEADER || capacity < sizeof(s_ticket))
    return SPI_STATUS_INVALID_ARG;
  uint8_t password_mode = payload[0], clients = payload[1], name_length = payload[2];
  uint8_t password_length = payload[3], ip_length = payload[4];
  if (password_mode > HOTSPOT_PASSWORD_OPEN || clients < 1 ||
      clients > CONNECTION_SETTINGS_WIFI_MAX_CLIENTS || name_length < 1 ||
      name_length > HOTSPOT_SSID_MAX || ip_length > HOTSPOT_IP_MAX ||
      length != HOTSPOT_SAVE_HEADER + name_length + password_length + ip_length ||
      (password_mode == HOTSPOT_PASSWORD_REPLACE
           ? password_length < CONNECTION_SETTINGS_PASSWORD_MIN ||
                 password_length > CONNECTION_SETTINGS_PASSWORD_MAX
           : password_length != 0) ||
      memchr(payload + HOTSPOT_SAVE_HEADER, 0, length - HOTSPOT_SAVE_HEADER))
    return SPI_STATUS_INVALID_ARG;
  const uint8_t *ip = payload + HOTSPOT_SAVE_HEADER + name_length + password_length;
  if (ip_length != 0 && !valid_ip(ip, ip_length))
    return SPI_STATUS_INVALID_ARG;
  connection_settings_status_t status;
  connection_settings_get_status(&status);
  if (status.is_busy || s_ticket == UINT32_MAX)
    return SPI_STATUS_BUSY;
  tos_config_wifi_t config;
  connection_settings_get_config(&config, NULL);
  memset(config.ap.ssid, 0, sizeof(config.ap.ssid));
  memcpy(config.ap.ssid, payload + HOTSPOT_SAVE_HEADER, name_length);
  config.ap.max_conn = clients;
  if (password_mode != HOTSPOT_PASSWORD_KEEP) {
    memset(config.ap.password, 0, sizeof(config.ap.password));
    memcpy(config.ap.password, payload + HOTSPOT_SAVE_HEADER + name_length, password_length);
  }
  if (ip_length != 0) {
    memset(config.ap.ip_addr, 0, sizeof(config.ap.ip_addr));
    memcpy(config.ap.ip_addr, ip, ip_length);
  }
  esp_err_t error = connection_settings_store_wifi(&config);
  memset(&config, 0, sizeof(config));
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Hotspot preference request failed: %s", esp_err_to_name(error));
    led_signal_warning();
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  s_previous_revision = status.revision;
  ++s_ticket;
  memcpy(out, &s_ticket, sizeof(s_ticket));
  *out_length = sizeof(s_ticket);
  return SPI_STATUS_OK;
}
