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

#include "host_link_header_spi.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_log.h"
#include "header_spi.h"
#include "led_control.h"
#include "spi_protocol.h"
#define HEADER_OPEN_BYTES   7U
#define HEADER_STATUS_BYTES 9U
#define HEADER_CLOCK_MIN    100000U
#define HEADER_CLOCK_MAX    4000000U
#define HEADER_MODE_MAX     3U
static const char *TAG = "HOST_HEADER_SPI";
static atomic_bool s_owns_spi;
static bool s_is_ready;
static header_spi_config_t s_config;

bool host_header_spi_is_active(void) {
  return atomic_load(&s_owns_spi);
}

void host_header_spi_stop(void) {
  if (!atomic_load(&s_owns_spi))
    return;
  s_is_ready = false;
  if (header_spi_close() == ESP_OK) {
    atomic_store(&s_owns_spi, false);
    ESP_LOGI(TAG, "External SPI released");
    led_signal_info();
  }
}

uint8_t host_header_spi_handle(uint16_t command,
                               const uint8_t *payload,
                               uint16_t length,
                               uint8_t *out,
                               uint16_t capacity,
                               uint16_t *out_length) {
  *out_length = 0;
  bool is_owned = atomic_load(&s_owns_spi);
  esp_err_t error = ESP_OK;
  if (command == SPI_ID_HOST_HEADER_SPI_OPEN) {
    if (payload == NULL || length != HEADER_OPEN_BYTES)
      return SPI_STATUS_INVALID_ARG;
    header_spi_config_t config = {.clock_hz = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                                              ((uint32_t)payload[2] << 16) |
                                              ((uint32_t)payload[3] << 24),
                                  .cs_pin = payload[4],
                                  .control_pin = payload[5],
                                  .mode = payload[6]};
    if (config.clock_hz < HEADER_CLOCK_MIN || config.clock_hz > HEADER_CLOCK_MAX ||
        config.mode > HEADER_MODE_MAX || config.cs_pin == config.control_pin ||
        (config.cs_pin != HEADER_SPI_DEBUG_DM_PIN && config.cs_pin != HEADER_SPI_DEBUG_DP_PIN) ||
        (config.control_pin != HEADER_SPI_DEBUG_DM_PIN &&
         config.control_pin != HEADER_SPI_DEBUG_DP_PIN))
      return SPI_STATUS_INVALID_ARG;
    if (is_owned)
      return s_is_ready && config.clock_hz == s_config.clock_hz &&
                     config.cs_pin == s_config.cs_pin &&
                     config.control_pin == s_config.control_pin && config.mode == s_config.mode
                 ? SPI_STATUS_OK
                 : SPI_STATUS_BUSY;
    if (header_spi_is_active())
      return SPI_STATUS_BUSY;
    s_config = config;
    error = header_spi_open(&config);
    s_is_ready = error == ESP_OK;
    atomic_store(&s_owns_spi, header_spi_is_active());
    if (error == ESP_OK) {
      ESP_LOGI(TAG, "External SPI reserved");
      led_signal_info();
    }
  } else if (command == SPI_ID_HOST_HEADER_SPI_STATUS) {
    if (length != 0 || capacity < HEADER_STATUS_BYTES)
      return SPI_STATUS_INVALID_ARG;
    memset(out, 0, HEADER_STATUS_BYTES);
    out[0] = 1;
    out[1] = (is_owned ? 1 : 0) | (s_is_ready ? 2 : 0);
    if (is_owned) {
      out[2] = s_config.cs_pin;
      out[3] = s_config.control_pin;
      out[4] = s_config.mode;
      memcpy(out + 5, &s_config.clock_hz, sizeof(s_config.clock_hz));
    }
    *out_length = HEADER_STATUS_BYTES;
    return SPI_STATUS_OK;
  } else if (command == SPI_ID_HOST_HEADER_SPI_CLOSE) {
    if (length != 0 || capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    host_header_spi_stop();
    out[0] = host_header_spi_is_active();
    *out_length = 1;
    return SPI_STATUS_OK;
  } else if (command == SPI_ID_HOST_HEADER_SPI_TRANSFER) {
    if (payload == NULL || length == 0 || length > HEADER_SPI_TRANSFER_MAX || capacity < length)
      return SPI_STATUS_INVALID_ARG;
    if (!is_owned || !s_is_ready)
      return SPI_STATUS_BUSY;
    error = header_spi_transfer(payload, out, length);
    if (error == ESP_OK)
      *out_length = length;
  } else if (command == SPI_ID_HOST_HEADER_SPI_CONTROL) {
    if (payload == NULL || length != 1 || payload[0] > 1)
      return SPI_STATUS_INVALID_ARG;
    if (!is_owned || !s_is_ready)
      return SPI_STATUS_BUSY;
    error = header_spi_write(s_config.control_pin, payload[0] != 0);
  } else {
    return SPI_STATUS_UNSUPPORTED;
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "SPI request failed: %s", esp_err_to_name(error));
    led_signal_warning();
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  return SPI_STATUS_OK;
}
