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

#include "host_link_gpio.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_log.h"
#include "gpio_header.h"
#include "led_control.h"
#include "spi_protocol.h"
#define GPIO_SNAPSHOT_BYTES 98U
#define GPIO_LABEL_BYTES    16U
#define GPIO_FUNCTION_BYTES 24U
#define GPIO_OWNER_BYTES    48U
#define GPIO_STATE_UNKNOWN  UINT8_MAX
#define GPIO_ACTION_MODE    0U
#define GPIO_ACTION_LEVEL   1U
#define GPIO_ACTION_DUTY    2U
static const char *TAG = "HOST_GPIO";
static atomic_bool s_owns_header;

bool host_gpio_is_active(void) {
  return atomic_load(&s_owns_header);
}

void host_gpio_stop(void) {
  if (!atomic_load(&s_owns_header))
    return;
  esp_err_t error = gpio_header_restore_all();
  if (error == ESP_OK) {
    atomic_store(&s_owns_header, false);
    ESP_LOGI(TAG, "External GPIO released");
    led_signal_info();
  }
}

uint8_t host_gpio_handle(uint16_t command,
                         const uint8_t *payload,
                         uint16_t length,
                         uint8_t *out,
                         uint16_t capacity,
                         uint16_t *out_length) {
  *out_length = 0;
  bool is_owned = atomic_load(&s_owns_header);
  esp_err_t error = ESP_OK;
  if (command == SPI_ID_HOST_GPIO_INFO) {
    if (length != 1 || payload == NULL || payload[0] == 0 || payload[0] > GPIO_HEADER_COUNT ||
        capacity < GPIO_SNAPSHOT_BYTES)
      return SPI_STATUS_INVALID_ARG;
    int index = payload[0] - 1;
    const gpio_hdr_info_t *info = gpio_header_info(index);
    if (info == NULL)
      return SPI_STATUS_ERROR;
    memset(out, 0, GPIO_SNAPSHOT_BYTES);
    out[0] = 1;
    out[1] = info->pin;
    out[2] = (uint8_t)info->gpio;
    out[3] = info->klass;
    out[4] = gpio_header_is_actionable(index);
    out[5] = is_owned && out[4] ? gpio_header_mode(index) : GPIO_STATE_UNKNOWN;
    out[6] = is_owned && out[4] ? gpio_header_level(index) : GPIO_STATE_UNKNOWN;
    int level = is_owned && out[4] ? gpio_header_read(index) : -1;
    out[7] = level < 0 ? GPIO_STATE_UNKNOWN : (uint8_t)level;
    out[8] = is_owned && out[4] ? gpio_header_pwm_get(index) : GPIO_STATE_UNKNOWN;
    out[9] = is_owned;
    memcpy(out + 10, info->label, strnlen(info->label, GPIO_LABEL_BYTES - 1));
    memcpy(out + 26, info->func, strnlen(info->func, GPIO_FUNCTION_BYTES - 1));
    memcpy(out + 50, info->owner, strnlen(info->owner, GPIO_OWNER_BYTES - 1));
    *out_length = GPIO_SNAPSHOT_BYTES;
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_GPIO_OPEN) {
    if (length != 0)
      return SPI_STATUS_INVALID_ARG;
    if (is_owned)
      return SPI_STATUS_OK;
    error = gpio_header_begin();
    if (error == ESP_OK) {
      atomic_store(&s_owns_header, true);
      ESP_LOGI(TAG, "External GPIO reserved");
      led_signal_info();
    }
  } else if (command == SPI_ID_HOST_GPIO_CLOSE) {
    if (length != 0 || capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    host_gpio_stop();
    out[0] = host_gpio_is_active();
    *out_length = 1;
    return SPI_STATUS_OK;
  } else if (command == SPI_ID_HOST_GPIO_SET) {
    if (length != 3 || payload == NULL || payload[0] == 0 || payload[0] > GPIO_HEADER_COUNT ||
        payload[1] > GPIO_ACTION_DUTY ||
        (payload[1] == GPIO_ACTION_MODE && payload[2] > GPIO_HDR_MODE_PWM) ||
        (payload[1] == GPIO_ACTION_LEVEL && payload[2] > 1) ||
        (payload[1] == GPIO_ACTION_DUTY && payload[2] > 100))
      return SPI_STATUS_INVALID_ARG;
    if (!is_owned)
      return SPI_STATUS_BUSY;
    int index = payload[0] - 1;
    if (!gpio_header_is_actionable(index))
      return SPI_STATUS_INVALID_ARG;
    switch (payload[1]) {
      case GPIO_ACTION_MODE:
        error = gpio_header_set_mode(index, payload[2]);
        break;
      case GPIO_ACTION_LEVEL:
        error = gpio_header_write(index, payload[2] != 0);
        break;
      case GPIO_ACTION_DUTY:
        error = gpio_header_pwm_duty(index, payload[2]);
        break;
    }
  } else {
    return SPI_STATUS_UNSUPPORTED;
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "GPIO request failed: %s", esp_err_to_name(error));
    led_signal_warning();
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  return SPI_STATUS_OK;
}
