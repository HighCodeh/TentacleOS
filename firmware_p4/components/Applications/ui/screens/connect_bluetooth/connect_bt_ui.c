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

#include "connect_bt_ui.h"
#include "esp_attr.h"

#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ble_scanner.h"
#include "bluetooth_service.h"
#include "esp_log.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "sys_prio.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_theme.h"
#include "ui_chrome.h"

static const char *TAG = "CONNECT_BT_UI";

#define BT_MAX_DEVICES        12
#define BT_SCAN_TIMEOUT_MS    15000
#define BT_SCAN_POLL_MS       150
#define BT_CONNECT_TIMEOUT_MS 32000
#define BT_TASK_STACK         6144
#define BT_REFRESH_MS         100
#define BT_CONNECT_POLL_MS    250

typedef enum { BT_SCANNING, BT_READY, BT_SCAN_FAILED } bt_state_t;

typedef struct {
  char name[32];
  uint8_t addr[6];
  uint8_t addr_type;
  int8_t rssi;
} bt_device_t;

static lv_obj_t *s_screen;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
EXT_RAM_BSS_ATTR static bt_device_t s_devices[BT_MAX_DEVICES];
static bt_state_t s_state;
static int s_count;
static lv_timer_t *s_refresh_timer;
// The worker publishes result storage before releasing busy; only the UI consumes it.
static atomic_bool s_is_worker_busy;
static atomic_uint s_generation;
static bool s_is_result_pending;
static bool s_is_connect_job;
static uint32_t s_job_generation;
static bt_device_t s_target;
EXT_RAM_BSS_ATTR static bt_device_t s_result_devices[BT_MAX_DEVICES];
static int s_result_count;
static esp_err_t s_result;

static void connect_bt_input(const input_event_t *ev, void *ctx);
static bool build_screen(void);

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_connect_bt_close();
    s_screen = NULL;
  }
}

void ui_connect_bt_close(void) {
  atomic_fetch_add(&s_generation, 1);
  if (s_refresh_timer != NULL) {
    lv_timer_delete(s_refresh_timer);
    s_refresh_timer = NULL;
  }
}

static void result_tick(lv_timer_t *timer) {
  (void)timer;
  if (!s_is_result_pending || atomic_load(&s_is_worker_busy))
    return;
  s_is_result_pending = false;
  if (s_job_generation != atomic_load(&s_generation)) {
    s_state = BT_SCAN_FAILED;
    build_screen();
    return;
  }
  if (s_is_connect_job) {
    if (s_result == ESP_OK) {
      ui_feedback(UI_FB_READ);
      notify(NOTIFY_INFO, "BLE device connected");
    } else {
      notify(NOTIFY_WARNING,
             s_result == ESP_ERR_TIMEOUT ? "BLE connection timed out" : "BLE connection failed");
    }
  } else {
    s_count = s_result_count;
    memcpy(s_devices, s_result_devices, sizeof(s_devices));
    s_state = s_result == ESP_OK ? BT_READY : BT_SCAN_FAILED;
    build_screen();
  }
}

static void scan_task(void *arg) {
  (void)arg;
  s_result_count = 0;
  s_result = ESP_FAIL;
  if (s_job_generation != atomic_load(&s_generation) || !ble_scanner_start())
    goto cleanup;

  uint32_t waited = 0;
  while (ble_scanner_is_scanning() && waited < BT_SCAN_TIMEOUT_MS) {
    vTaskDelay(pdMS_TO_TICKS(BT_SCAN_POLL_MS));
    waited += BT_SCAN_POLL_MS;
  }
  if (ble_scanner_is_scanning()) {
    s_result = ESP_ERR_TIMEOUT;
    goto cleanup;
  }

  uint16_t count = 0;
  bluetooth_service_scan_result_t *results = ble_scanner_get_results(&count);
  if (results != NULL || count == 0) {
    for (uint16_t i = 0; i < count && s_result_count < BT_MAX_DEVICES; ++i) {
      bt_device_t *dst = &s_result_devices[s_result_count++];
      snprintf(dst->name,
               sizeof(dst->name),
               "%.31s",
               results[i].name[0] ? results[i].name : "(unnamed)");
      memcpy(dst->addr, results[i].addr, sizeof(dst->addr));
      dst->addr_type = results[i].addr_type;
      dst->rssi = (int8_t)results[i].rssi;
    }
    s_result = ESP_OK;
  }
  ble_scanner_free_results();
cleanup:
  atomic_store(&s_is_worker_busy, false);
  vTaskDelete(NULL);
}

static void connect_task(void *arg) {
  (void)arg;
  s_result = ESP_FAIL;
  if (s_job_generation != atomic_load(&s_generation))
    goto cleanup;
  const bt_device_t target = s_target;
  int before = bluetooth_service_get_connected_count();
  esp_err_t error = bluetooth_service_connect(target.addr, target.addr_type, NULL);
  uint32_t waited = 0;
  while (error == ESP_OK && bluetooth_service_get_connected_count() <= before &&
         waited < BT_CONNECT_TIMEOUT_MS && s_job_generation == atomic_load(&s_generation)) {
    vTaskDelay(pdMS_TO_TICKS(BT_CONNECT_POLL_MS));
    waited += BT_CONNECT_POLL_MS;
  }
  if (error == ESP_OK && bluetooth_service_get_connected_count() <= before)
    error = ESP_ERR_TIMEOUT;
  s_result = error;
cleanup:
  atomic_store(&s_is_worker_busy, false);
  vTaskDelete(NULL);
}

static void begin_scan(void) {
  if (atomic_load(&s_is_worker_busy) || s_is_result_pending || s_refresh_timer == NULL)
    return;
  if (s_state != BT_SCANNING) {
    s_state = BT_SCANNING;
    if (!build_screen())
      return;
  }
  s_is_connect_job = false;
  s_job_generation = atomic_load(&s_generation);
  s_is_result_pending = true;
  atomic_store(&s_is_worker_busy, true);
  if (xTaskCreatePinnedToCore(scan_task,
                              "bt_connect_scan",
                              BT_TASK_STACK,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    atomic_store(&s_is_worker_busy, false);
    s_is_result_pending = false;
    s_state = BT_SCAN_FAILED;
    ESP_LOGE(TAG, "Cannot allocate Bluetooth scan worker");
    build_screen();
  }
}

static bool build_screen(void) {
  lv_obj_t *previous = s_screen;
  s_screen = NULL;
  if (previous != NULL)
    lv_obj_delete(previous);
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);

  s_menu = menu_component_create(s_screen, "BLE DEVICES", "/assets/icons/bluetooth.bin");
  if (s_menu.items_cont == NULL)
    goto cleanup;
  if (s_state == BT_SCANNING) {
    if (menu_component_add_item(
            &s_menu, "/assets/icons/bluetooth_searching.bin", "Scanning on C5...") == NULL)
      goto cleanup;
    menu_component_set_hint(&s_menu, "BACK Cancel");
  } else if (s_state == BT_SCAN_FAILED) {
    if (menu_component_add_item(
            &s_menu, "/assets/icons/bluetooth_searching.bin", "Scan failed / no response") == NULL)
      goto cleanup;
    menu_component_set_hint(&s_menu, "RIGHT Rescan  BACK");
  } else if (s_count == 0) {
    if (menu_component_add_item(
            &s_menu, "/assets/icons/bluetooth_searching.bin", "No devices found") == NULL)
      goto cleanup;
    menu_component_set_hint(&s_menu, "RIGHT Rescan  BACK");
  } else {
    char label[48];
    for (int i = 0; i < s_count; i++) {
      snprintf(label, sizeof(label), "%.31s  %d dBm", s_devices[i].name, s_devices[i].rssi);
      if (menu_component_add_item(&s_menu, "/assets/icons/bluetooth.bin", label) == NULL)
        goto cleanup;
    }
    menu_component_set_hint(&s_menu, "OK Connect  RIGHT Rescan  BACK");
  }
  ui_input_set_screen_handler(connect_bt_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  return true;
cleanup:
  if (s_screen != NULL) {
    lv_obj_delete(s_screen);
    s_screen = NULL;
  }
  ESP_LOGE(TAG, "Cannot allocate Bluetooth connection screen");
  ui_switch_screen(SCREEN_CONNECTION_SETTINGS);
  notify(NOTIFY_WARNING, "Bluetooth screen unavailable");
  return false;
}

static void connect_bt_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  bool press = ev->action == INPUT_ACTION_PRESS;
  bool nav = press || ev->action == INPUT_ACTION_REPEAT;
  if (ev->button == INPUT_BTN_BACK && press) {
    ui_switch_screen(SCREEN_CONNECTION_SETTINGS);
    return;
  }
  if (atomic_load(&s_is_worker_busy) || s_is_result_pending || s_refresh_timer == NULL)
    return;
  if (s_state != BT_READY || s_count == 0) {
    if (ev->button == INPUT_BTN_RIGHT && press)
      begin_scan();
    return;
  }
  if (ev->button == INPUT_BTN_DOWN && nav)
    menu_component_next(&s_menu);
  else if (ev->button == INPUT_BTN_UP && nav)
    menu_component_prev(&s_menu);
  else if (ev->button == INPUT_BTN_RIGHT && press)
    begin_scan();
  else if (ev->button == INPUT_BTN_OK && press) {
    int sel = menu_component_get_selected(&s_menu);
    if (sel >= 0 && sel < s_count) {
      s_target = s_devices[sel];
      s_is_connect_job = true;
      s_job_generation = atomic_load(&s_generation);
      s_is_result_pending = true;
      atomic_store(&s_is_worker_busy, true);
      notify(NOTIFY_INFO, "Connecting over BLE...");
      if (xTaskCreatePinnedToCore(connect_task,
                                  "bt_connect",
                                  BT_TASK_STACK,
                                  NULL,
                                  SYS_PRIO_SERVICE_LO,
                                  NULL,
                                  SYS_CORE_RADIO) != pdPASS) {
        atomic_store(&s_is_worker_busy, false);
        s_is_result_pending = false;
        notify(NOTIFY_WARNING, "No memory for BLE task");
      }
    }
  }
}

void ui_connect_bt_open(void) {
  ui_connect_bt_close();
  s_state = BT_SCANNING;
  s_count = 0;
  if (!build_screen())
    return;
  s_refresh_timer = lv_timer_create(result_tick, BT_REFRESH_MS, NULL);
  if (s_refresh_timer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate Bluetooth screen timer");
    menu_component_set_hint(&s_menu, "Unavailable  BACK exit");
    notify(NOTIFY_WARNING, "Bluetooth screen unavailable");
    return;
  }
  if (s_is_result_pending || atomic_load(&s_is_worker_busy)) {
    menu_component_set_hint(&s_menu, "Previous operation finishing  BACK");
    return;
  }
  begin_scan();
  ESP_LOGI(TAG, "BLE connection screen opened (real C5 scan)");
}
