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

#include "connect_wifi_ui.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include "keyboard_ui.h"
#include "led_control.h"
#include "msgbox_ui.h"
#include "ui_manager.h"
#include "wifi_service.h"
#include "wifi_live_scan_ui.h"

static const char *TAG = "CONNECT_WIFI_UI";

#define WIFI_TASK_STACK_SIZE    8192
#define CONNECT_POLL_MS         250
#define CONNECT_TIMEOUT_MS      20000
#define CONNECT_STATE_IDLE      0
#define CONNECT_STATE_FAILED    1
#define CONNECT_STATE_CONNECTED 2
#define CONNECT_STATE_PASSWORD  3
#define WIFI_SSID_BYTES         32
#define WIFI_PASSWORD_BYTES     64

static char s_connect_ssid[WIFI_SSID_BYTES + 1];
static char s_connect_pass[WIFI_PASSWORD_BYTES + 1];
static bool s_use_saved_password, s_is_secured, s_connect_cancelled, s_connecting;
static portMUX_TYPE s_connect_lock = portMUX_INITIALIZER_UNLOCKED;
static lv_timer_t *s_connect_timer;
static uint8_t s_connect_state;
static uint8_t s_connect_ip[4];

static void on_keyboard_submit(const char *text, void *user_data);

static bool connection_busy(void) {
  portENTER_CRITICAL(&s_connect_lock);
  bool is_busy = s_connecting;
  portEXIT_CRITICAL(&s_connect_lock);
  return is_busy;
}

static bool connection_cancelled(void) {
  portENTER_CRITICAL(&s_connect_lock);
  bool is_cancelled = s_connect_cancelled;
  portEXIT_CRITICAL(&s_connect_lock);
  return is_cancelled;
}

static void edit_password(bool confirm) {
  if (!confirm || ui_current_screen() != SCREEN_CONNECT_WIFI)
    return;
  keyboard_open_config(&(keyboard_config_t){.title = "Wi-Fi password",
                                            .initial = NULL,
                                            .max_chars = WIFI_PASSWORD_BYTES,
                                            .min_chars = 1,
                                            .mode = KEYBOARD_PASSWORD},
                       on_keyboard_submit,
                       NULL);
}

static void connect_done_cb(lv_timer_t *timer) {
  (void)timer;
  uint8_t ip[sizeof(s_connect_ip)];
  portENTER_CRITICAL(&s_connect_lock);
  uint8_t state = s_connect_state;
  s_connect_state = CONNECT_STATE_IDLE;
  memcpy(ip, s_connect_ip, sizeof(ip));
  portEXIT_CRITICAL(&s_connect_lock);
  if (state == CONNECT_STATE_IDLE || ui_current_screen() != SCREEN_CONNECT_WIFI)
    return;

  wifi_live_scan_ui_set_connecting(false);
  if (state == CONNECT_STATE_PASSWORD) {
    edit_password(true);
  } else if (state == CONNECT_STATE_CONNECTED) {
    char msg[48];
    snprintf(msg, sizeof(msg), "CONNECTED\n%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    ESP_LOGI(TAG, "Wi-Fi connected");
    led_signal_info();
    msgbox_open(LV_SYMBOL_OK, msg, "OK", NULL, NULL);
  } else {
    ESP_LOGW(TAG, "Wi-Fi connection failed");
    led_signal_warning();
    msgbox_open(LV_SYMBOL_CLOSE,
                "CONNECT FAILED\nCheck network or password",
                s_is_secured ? "Password" : "OK",
                s_is_secured ? "Back" : NULL,
                s_is_secured ? edit_password : NULL);
  }
}

static void wifi_connect_task(void *arg) {
  (void)arg;
  uint8_t ip[sizeof(s_connect_ip)] = {0};
  uint8_t state = CONNECT_STATE_FAILED;
  esp_err_t err =
      wifi_service_connect_to_ap(s_connect_ssid, s_use_saved_password ? NULL : s_connect_pass);
  if (err == ESP_ERR_NOT_FOUND && s_use_saved_password) {
    state = CONNECT_STATE_PASSWORD;
  } else {
    uint32_t waited = 0;
    while (err == ESP_OK && !connection_cancelled() && waited < CONNECT_TIMEOUT_MS) {
      const char *ssid = wifi_service_get_connected_ssid();
      if (ssid != NULL && strcmp(ssid, s_connect_ssid) == 0 &&
          wifi_service_get_ip(0, ip) == ESP_OK && (ip[0] || ip[1] || ip[2] || ip[3])) {
        state = CONNECT_STATE_CONNECTED;
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(CONNECT_POLL_MS));
      waited += CONNECT_POLL_MS;
    }
  }
  portENTER_CRITICAL(&s_connect_lock);
  memset(s_connect_pass, 0, sizeof(s_connect_pass));
  memcpy(s_connect_ip, ip, sizeof(ip));
  s_connect_state = s_connect_cancelled ? CONNECT_STATE_IDLE : state;
  s_connecting = false;
  portEXIT_CRITICAL(&s_connect_lock);
  vTaskDelete(NULL);
}

static void start_connection(const char *password) {
  if (connection_busy() || s_connect_timer == NULL)
    return;
  s_use_saved_password = password == NULL;
  strncpy(s_connect_pass, password != NULL ? password : "", sizeof(s_connect_pass) - 1);
  s_connect_pass[sizeof(s_connect_pass) - 1] = '\0';
  portENTER_CRITICAL(&s_connect_lock);
  s_connect_cancelled = false;
  s_connect_state = CONNECT_STATE_IDLE;
  s_connecting = true;
  portEXIT_CRITICAL(&s_connect_lock);
  wifi_live_scan_ui_set_connecting(true);
  ESP_LOGI(TAG, "Connecting to '%s'", s_connect_ssid);
  led_signal_info();
  if (xTaskCreatePinnedToCore(wifi_connect_task,
                              "wifi_conn",
                              WIFI_TASK_STACK_SIZE,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_connect_lock);
    memset(s_connect_pass, 0, sizeof(s_connect_pass));
    s_connecting = false;
    s_connect_state = CONNECT_STATE_FAILED;
    portEXIT_CRITICAL(&s_connect_lock);
    ESP_LOGE(TAG, "Failed to create Wi-Fi connection worker");
    led_signal_error();
  }
}

static void on_keyboard_submit(const char *text, void *user_data) {
  (void)user_data;
  if (ui_current_screen() == SCREEN_CONNECT_WIFI)
    start_connection(text);
}

static void connect_selected(const wifi_ap_record_t *ap, void *ctx) {
  (void)ctx;
  if (connection_busy() || ui_current_screen() != SCREEN_CONNECT_WIFI)
    return;
  if (ap->ssid[0] == '\0') {
    msgbox_open(LV_SYMBOL_WIFI, "Hidden network: SSID unavailable", "OK", NULL, NULL);
    return;
  }
  memcpy(s_connect_ssid, ap->ssid, WIFI_SSID_BYTES);
  s_connect_ssid[WIFI_SSID_BYTES] = '\0';
  s_is_secured = ap->authmode != WIFI_AUTH_OPEN;
  start_connection(s_is_secured ? NULL : "");
}

static void scan_closed(void *ctx) {
  (void)ctx;
  if (ui_current_screen() == SCREEN_CONNECT_WIFI)
    ui_switch_screen(SCREEN_WIFI_MENU);
}

void ui_connect_wifi_close(void) {
  wifi_live_scan_ui_close();
  if (s_connect_timer != NULL) {
    lv_timer_delete(s_connect_timer);
    s_connect_timer = NULL;
  }
  portENTER_CRITICAL(&s_connect_lock);
  s_connect_cancelled = true;
  s_connect_state = CONNECT_STATE_IDLE;
  portEXIT_CRITICAL(&s_connect_lock);
}

static void open_failed(void *message) {
  ui_switch_screen(SCREEN_WIFI_MENU);
  msgbox_open(LV_SYMBOL_WIFI, (const char *)message, "OK", NULL, NULL);
}

void ui_connect_wifi_open(void) {
  ui_connect_wifi_close();
  if (connection_busy()) {
    ui_async_call(open_failed, "Previous connection is stopping. Try again.");
    return;
  }
  s_connect_timer = lv_timer_create(connect_done_cb, CONNECT_POLL_MS, NULL);
  esp_err_t err = s_connect_timer != NULL
                      ? wifi_live_scan_ui_open(SPI_WIFI_BAND_DUAL, scan_closed, NULL)
                      : ESP_ERR_NO_MEM;
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Could not open Wi-Fi browser: %s", esp_err_to_name(err));
    led_signal_error();
    ui_connect_wifi_close();
    ui_async_call(open_failed, "Could not start Wi-Fi scan. Try again.");
    return;
  }
  wifi_live_scan_ui_set_connect_action(connect_selected, NULL);
  ESP_LOGI(TAG, "Networks screen opened (live connection browser)");
}
