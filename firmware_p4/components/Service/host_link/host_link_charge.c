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

#include "host_link_charge.h"

#include <stddef.h>

#include "esp_log.h"

#include "battery_service.h"
#include "led_control.h"
#include "spi_protocol.h"

static const char *TAG = "HOST_CHARGE";

uint8_t host_charge_handle(uint16_t command,
                           const uint8_t *payload,
                           uint16_t length,
                           uint8_t *out,
                           uint16_t capacity,
                           uint16_t *out_length) {
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command != SPI_ID_HOST_CHARGE_REQUEST)
    return SPI_STATUS_UNSUPPORTED;
  if (payload == NULL || length != 1 || payload[0] > 1 || out == NULL || capacity < 1)
    return SPI_STATUS_INVALID_ARG;
  esp_err_t error = battery_service_request_charge(payload[0] != 0);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Charge request rejected: %s", esp_err_to_name(error));
    led_signal_warning();
    return error == ESP_ERR_TIMEOUT ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  out[0] = payload[0];
  *out_length = 1;
  ESP_LOGI(TAG, "Charging %s requested", payload[0] ? "enable" : "pause");
  led_signal_info();
  return SPI_STATUS_OK;
}
