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

#include "host_link_theme.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_log.h"

#include "led_control.h"
#include "spi_protocol.h"
#include "tos_config.h"
#include "tos_storage_paths.h"
#include "ui_manager.h"
#include "ui_theme.h"

static const char *TAG = "HOST_THEME";

#define THEME_NAME_MAX    32
#define THEME_STATUS_SIZE 5

static char s_theme_name[THEME_NAME_MAX];
static atomic_bool s_is_pending;
static atomic_int_least32_t s_last_error;
static uint32_t s_ticket;

static void apply_theme_cb(void *arg) {
  (void)arg;
  esp_err_t error = ui_theme_load_from_name(s_theme_name);
  if (error == ESP_OK) {
    strlcpy(g_config_screen.theme, s_theme_name, sizeof(g_config_screen.theme));
    error = tos_config_save(TOS_PATH_CONFIG_SCREEN, "screen");
    ui_relayout_current_screen();
  }
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Theme applied and saved: %s", s_theme_name);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Theme update failed: %s", esp_err_to_name(error));
    led_signal_error();
  }
  atomic_store(&s_last_error, error);
  atomic_store(&s_is_pending, false);
}

uint8_t host_theme_handle(uint16_t cmd,
                          const uint8_t *payload,
                          uint16_t plen,
                          uint8_t *out_data,
                          uint16_t out_cap,
                          uint16_t *out_len) {
  if (out_len != NULL)
    *out_len = 0;
  if (cmd == SPI_ID_SYSTEM_THEME_STATUS) {
    if (payload == NULL || plen != sizeof(s_ticket) || out_data == NULL || out_len == NULL ||
        out_cap < THEME_STATUS_SIZE)
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
    bool is_pending = atomic_load(&s_is_pending);
    int32_t error = is_pending ? ESP_OK : atomic_load(&s_last_error);
    out_data[0] = is_pending ? 1 : 0;
    memcpy(out_data + 1, &error, sizeof(error));
    *out_len = THEME_STATUS_SIZE;
    return SPI_STATUS_OK;
  }
  if (cmd != SPI_ID_SYSTEM_SET_THEME)
    return SPI_STATUS_UNSUPPORTED;
  if (out_data == NULL || out_len == NULL || out_cap < sizeof(s_ticket))
    return SPI_STATUS_INVALID_ARG;

  if (payload == NULL || plen == 0)
    return SPI_STATUS_INVALID_ARG;

  size_t name_len = plen;
  if (payload[name_len - 1] == '\0')
    name_len--;
  if (name_len == 0 || name_len >= sizeof(s_theme_name) ||
      name_len >= sizeof(g_config_screen.theme) || memchr(payload, '\0', name_len) != NULL ||
      memchr(payload, '/', name_len) != NULL || memchr(payload, '\\', name_len) != NULL ||
      payload[0] == '.')
    return SPI_STATUS_INVALID_ARG;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_is_pending, &expected, true))
    return SPI_STATUS_BUSY;
  memcpy(s_theme_name, payload, name_len);
  s_theme_name[name_len] = '\0';
  if (++s_ticket == 0)
    ++s_ticket;
  atomic_store(&s_last_error, ESP_OK);

  if (!ui_acquire()) {
    atomic_store(&s_is_pending, false);
    return SPI_STATUS_BUSY;
  }
  lv_result_t result = lv_async_call(apply_theme_cb, NULL);
  ui_release();
  if (result != LV_RESULT_OK) {
    atomic_store(&s_is_pending, false);
    ESP_LOGE(TAG, "Cannot schedule theme update");
    return SPI_STATUS_ERROR;
  }
  memcpy(out_data, &s_ticket, sizeof(s_ticket));
  *out_len = sizeof(s_ticket);
  return SPI_STATUS_OK;
}
