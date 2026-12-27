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

#include "wifi_target_clients_ui.h"

#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"

#include "led_control.h"
#include "msgbox_ui.h"
#include "ui_manager.h"
#include "wifi_live_scan_ui.h"

static const char *TAG = "WIFI_TARGET_CLIENTS_UI";
static uint32_t s_open_generation;

static void scan_closed(void *context);
static void open_failed(void *context);

void ui_wifi_target_clients_open(void) {
  void *context = (void *)(uintptr_t)++s_open_generation;
  esp_err_t error = wifi_live_scan_ui_open_clients(SPI_WIFI_BAND_DUAL, scan_closed, context);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Cannot open client observer: %s", esp_err_to_name(error));
    led_signal_error();
    ui_async_call(open_failed, context);
  }
}

static void scan_closed(void *context) {
  if ((uint32_t)(uintptr_t)context != s_open_generation ||
      ui_current_screen() != SCREEN_WIFI_TARGET_CLIENTS)
    return;
  ui_switch_screen(SCREEN_WIFI_MENU);
}

static void open_failed(void *context) {
  if ((uint32_t)(uintptr_t)context != s_open_generation ||
      ui_current_screen() != SCREEN_WIFI_TARGET_CLIENTS)
    return;
  ui_switch_screen(SCREEN_WIFI_MENU);
  msgbox_open(LV_SYMBOL_WIFI,
              "Observer unavailable. Stop the current Wi-Fi operation and retry.",
              "OK",
              NULL,
              NULL);
}
