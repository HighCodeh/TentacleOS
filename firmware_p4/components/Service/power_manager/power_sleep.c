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

#include "power_sleep.h"

#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include "board_pins.h"
#include "battery_service.h"
#include "board_service.h"
#include "connection_settings.h"
#include "input_manager.h"
#include "led_control.h"
#include "power_manager.h"
#include "resource_mgr.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "storage_init.h"
#include "tos_app_mgr.h"
#include "tusb_desc.h"

#define DEEP_IDLE_US           (10LL * 60 * 1000000)
#define SLEEP_BRIDGE_WAIT_MS   1000
#define SLEEP_UI_FRESH_US      1500000LL
#define MANUAL_SLEEP_WINDOW_US (30LL * 1000000)
#define SLEEP_US_PER_SECOND    1000000LL
#define MANUAL_SLEEP_DELAY_US  (2LL * 1000000)
#define LOCK_SAMPLE_PERIOD_US  (5LL * 1000000)

static const char *TAG = "POWER_SLEEP";
static bool s_is_light_enabled;
static bool s_display_sleep_requested;

static int64_t s_idle_since;
static uint32_t s_activity_ms;
static portMUX_TYPE s_ui_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_ui_idle;
static bool s_light_announced;
static int64_t s_last_lock_sample_us;
static bool s_ui_asleep;
static uint32_t s_ui_activity;
static int64_t s_ui_observed_at;
static int64_t s_manual_requested_at;
static bool s_manual_screen;
static const char *s_manual_reason = "OK: enter deep sleep";
static esp_err_t s_manual_error;

void power_sleep_request_light(void) {
  portENTER_CRITICAL(&s_ui_lock);
  s_display_sleep_requested = true;
  portEXIT_CRITICAL(&s_ui_lock);
}

bool power_sleep_take_light_request(void) {
  portENTER_CRITICAL(&s_ui_lock);
  bool is_requested = s_display_sleep_requested;
  s_display_sleep_requested = false;
  portEXIT_CRITICAL(&s_ui_lock);
  return is_requested;
}
static void set_status(const char *reason, esp_err_t error) {
  portENTER_CRITICAL(&s_ui_lock);
  s_manual_reason = reason;
  s_manual_error = error;
  portEXIT_CRITICAL(&s_ui_lock);
}

power_sleep_status_t power_sleep_get_status(void) {
  portENTER_CRITICAL(&s_ui_lock);
  int64_t requested = s_manual_requested_at;
  power_sleep_status_t status = {
      .is_pending = requested != 0, .reason = s_manual_reason, .error = s_manual_error};
  portEXIT_CRITICAL(&s_ui_lock);
  int64_t remaining = MANUAL_SLEEP_WINDOW_US - (esp_timer_get_time() - requested);
  if (requested && remaining > 0)
    status.remaining_seconds = (remaining + SLEEP_US_PER_SECOND - 1) / SLEEP_US_PER_SECOND;
  return status;
}

static bool is_idle(void);
static const char *idle_blocker(void);
static void enter_deep_sleep(void);
static void poll_idle(bool is_idle_screen, bool is_display_asleep, uint32_t activity_ms);

void power_sleep_request_deep(bool is_requested) {
  portENTER_CRITICAL(&s_ui_lock);
  s_manual_requested_at = is_requested ? esp_timer_get_time() : 0;
  s_manual_reason = is_requested ? "Preparing; release buttons" : "Cancelled; OK to retry";
  s_manual_error = ESP_OK;
  portEXIT_CRITICAL(&s_ui_lock);
}

void power_sleep_update_ui(bool is_idle_screen,
                           bool is_display_asleep,
                           uint32_t activity_ms,
                           bool is_manual_screen) {
  portENTER_CRITICAL(&s_ui_lock);
  s_ui_idle = is_idle_screen;
  s_manual_screen = is_manual_screen;
  s_ui_asleep = is_display_asleep;
  s_ui_activity = activity_ms;
  s_ui_observed_at = esp_timer_get_time();
  portEXIT_CRITICAL(&s_ui_lock);
}

bool power_sleep_defer_storage_health(void) {
  portENTER_CRITICAL(&s_ui_lock);
  bool asleep = s_ui_asleep;
  int64_t observed_at = s_ui_observed_at;
  portEXIT_CRITICAL(&s_ui_lock);
  return asleep && observed_at != 0 && esp_timer_get_time() - observed_at < SLEEP_UI_FRESH_US;
}

void power_sleep_process(void) {
  portENTER_CRITICAL(&s_ui_lock);
  bool idle = s_ui_idle;
  bool manual_screen = s_manual_screen;
  bool asleep = s_ui_asleep;
  uint32_t activity = s_ui_activity;
  int64_t observed_at = s_ui_observed_at;
  portEXIT_CRITICAL(&s_ui_lock);
  if (!observed_at || esp_timer_get_time() - observed_at >= SLEEP_UI_FRESH_US) {
    idle = false;
    manual_screen = false;
  }
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_ui_lock);
  int64_t requested_at = s_manual_requested_at;
  bool is_expired = requested_at != 0 && now - requested_at >= MANUAL_SLEEP_WINDOW_US;
  if (is_expired)
    s_manual_requested_at = 0;
  portEXIT_CRITICAL(&s_ui_lock);
  const char *blocker = NULL;
  if (requested_at != 0) {
    blocker = (idle || manual_screen) ? idle_blocker() : "Open Home or Deep sleep settings";
    if (blocker)
      set_status(blocker, is_expired ? ESP_ERR_TIMEOUT : ESP_OK);
  }
  if (is_expired) {
    if (!blocker)
      set_status("Request expired; OK to retry", ESP_ERR_TIMEOUT);
    ESP_LOGW(TAG, "Manual deep sleep expired: return Home, stop radios/apps and unplug USB");
    led_signal_warning();
  } else if (requested_at != 0 && now - requested_at >= MANUAL_SLEEP_DELAY_US && !blocker) {
    portENTER_CRITICAL(&s_ui_lock);
    bool is_pending = s_manual_requested_at == requested_at;
    if (is_pending)
      s_manual_requested_at = 0;
    portEXIT_CRITICAL(&s_ui_lock);
    if (is_pending) {
      s_activity_ms = input_last_activity_ms();
      esp_err_t error = power_manager_set_light_sleep(false);
      if (error == ESP_OK) {
        s_is_light_enabled = false;
        ESP_LOGI(TAG, "Manual deep sleep accepted");
        set_status("Preparing SD and C5", ESP_OK);
        enter_deep_sleep();
      } else {
        set_status("Could not disable light sleep", error);
        ESP_LOGW(TAG, "Manual deep sleep rejected: %s", esp_err_to_name(error));
        led_signal_warning();
      }
      s_idle_since = 0;
      return;
    }
  }
  poll_idle(idle, asleep, activity);
}

static bool is_idle(void) {
  return idle_blocker() == NULL;
}

static const char *idle_blocker(void) {
  battery_snapshot_t battery;
  if (!battery_service_get(&battery) || !battery.present)
    return "Battery telemetry unavailable";
  if (battery.vbus_present || power_manager_external_power())
    return "Unplug USB power";
  if (busb_host_owned())
    return "Close USB Host app";
  if (busb_msc_is_exposed())
    return "Exit USB Storage";
  if (usb_mux_is_native())
    return "Close native USB function";
  if (power_manager_companion_state() == SPI_POWER_ACTIVE)
    return "Enable Battery saver";
  if (!power_manager_is_idle())
    return "Active power lease; stop running functions";
  if (!board_service_idle_confirmed()) {
    connection_settings_radio_state_t radios;
    connection_settings_get_radios(&radios);
    if (radios.is_known && radios.wifi_on)
      return "C5 Wi-Fi is on; turn it off";
    if (radios.is_known && radios.ble_on)
      return "C5 Bluetooth is on; turn it off";
    return board_service_idle_blocker();
  }
  for (input_button_t button = 0; button < INPUT_BTN_COUNT; button++)
    if (input_is_down(button))
      return "Release all buttons";
  char app[1][TOS_APP_NAME_CAP];
  if (tos_app_mgr_list(app, 1) != 0)
    return "Close running apps";
  res_status_t resources[RES_COUNT];
  int count = resource_snapshot(resources, RES_COUNT);
  if (count != RES_COUNT)
    return "Resource state unavailable";
  for (int i = 0; i < count; i++)
    if (resources[i].used &&
        !(resources[i].id == RES_DISPLAY && resources[i].holder == RES_OWNER_UI))
      return "Peripheral busy; close active function";
  return NULL;
}

static void enter_deep_sleep(void) {
  bool is_peer_sleep_possible = false;
  bool has_resources = false;
  bool has_power = false;
  bool has_maintenance = false;
  bool has_bridge = false;
  bool was_mounted = storage_is_mounted();
  bool is_unmounted = false;
  const char *stage = "C5 deep sleep unsupported";
  esp_err_t error = ESP_ERR_NOT_SUPPORTED;
  if (!board_service_deep_sleep_supported())
    goto cleanup;
  stage = "Resources busy";
  error = resource_suspend_begin();
  if (error != ESP_OK)
    goto cleanup;
  has_resources = true;
  stage = "Power lease changed";
  error = power_manager_suspend_begin();
  if (error != ESP_OK)
    goto cleanup;
  has_power = true;
  stage = "SPI bridge busy";
  error = spi_bridge_maintenance_begin();
  if (error != ESP_OK)
    goto cleanup;
  has_maintenance = true;
  stage = "SPI bridge lock";
  error = spi_bridge_lock(SLEEP_BRIDGE_WAIT_MS);
  if (error != ESP_OK)
    goto cleanup;
  has_bridge = true;
  if (!board_service_idle_confirmed() || power_manager_external_power() ||
      input_last_activity_ms() != s_activity_ms) {
    stage = "Input or power changed during entry";
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  stage = "BACK wake setup";
  error = board_pins_prepare_sleep();
  if (error != ESP_OK)
    goto cleanup;
  if (was_mounted) {
    stage = "SD unmount failed";
    error = storage_deinit();
    if (error != ESP_OK)
      goto cleanup;
    is_unmounted = true;
  }
  if (power_manager_external_power() || input_last_activity_ms() != s_activity_ms) {
    stage = "Input or power changed during entry";
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  led_clear();
  board_pins_note_c5_sleep(true);
  is_peer_sleep_possible = true;
  stage = "C5 deep sleep request";
  error = spi_bridge_request_deep_sleep_locked(SLEEP_BRIDGE_WAIT_MS);
  if (error != ESP_OK) {
    if (error == ESP_ERR_INVALID_STATE || error == ESP_ERR_NOT_SUPPORTED ||
        error == ESP_ERR_INVALID_ARG) {
      is_peer_sleep_possible = false;
      board_pins_note_c5_sleep(false);
    }
    goto cleanup;
  }
  if (power_manager_external_power() || input_last_activity_ms() != s_activity_ms) {
    stage = "Input or power changed during entry";
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  stage = "C5 pin hold";
  error = board_pins_hold_c5_controls();
  if (error != ESP_OK)
    goto cleanup;
  ESP_LOGI(TAG, "Entering deep sleep; BACK wakes Highboy");
  stage = "Deep sleep entry rejected";
  error = esp_deep_sleep_try_to_start();
cleanup:
  // A rejected wake source or failed flush leaves a usable running system.
  if (has_bridge) {
    esp_err_t restore = board_pins_cancel_sleep();
    if (restore != ESP_OK)
      ESP_LOGE(TAG, "Sleep GPIO restore failed: %s", esp_err_to_name(restore));
    if (is_peer_sleep_possible) {
      esp_err_t wake = board_pins_wake_c5();
      if (wake != ESP_OK)
        ESP_LOGE(TAG, "C5 wake after cancelled sleep failed: %s", esp_err_to_name(wake));
    }
    spi_bridge_unlock();
  }
  if (is_unmounted && storage_init() != ESP_OK)
    ESP_LOGE(TAG, "Storage restore after sleep rejection failed");
  if (has_maintenance)
    spi_bridge_maintenance_end();
  if (has_power)
    power_manager_suspend_cancel();
  if (has_resources)
    resource_suspend_cancel();
  set_status(stage, error);
  ESP_LOGW(TAG, "Deep sleep deferred at %s: %s", stage, esp_err_to_name(error));
  led_signal_warning();
}

static void poll_idle(bool is_idle_screen, bool is_display_asleep, uint32_t activity_ms) {
  if (!is_display_asleep)
    s_light_announced = false;
  bool eligible = is_idle_screen && is_idle();
  bool idle = eligible && is_display_asleep;
  if (idle != s_is_light_enabled) {
    esp_err_t error = idle ? input_configure_wake_source() : ESP_OK;
    if (error == ESP_OK && idle)
      error = board_pins_prepare_light_sleep();
    if (error == ESP_OK)
      error = power_manager_set_light_sleep(idle);
    if (error == ESP_OK) {
      s_is_light_enabled = idle;
      if (idle && !s_light_announced) {
        led_signal_sleep();
        s_light_announced = true;
      }
      ESP_LOGI(TAG, "Automatic light sleep %s", idle ? "enabled" : "disabled");
    } else {
      idle = false;
      eligible = false;
      ESP_LOGW(TAG, "Sleep configuration failed: %s", esp_err_to_name(error));
    }
  }
  int64_t now = esp_timer_get_time();
  if (idle &&
      (s_last_lock_sample_us == 0 || now - s_last_lock_sample_us >= LOCK_SAMPLE_PERIOD_US)) {
    power_manager_sample_sleep_locks();
    s_last_lock_sample_us = now;
  } else if (!idle) {
    s_last_lock_sample_us = 0;
  }
  if (!eligible || activity_ms != s_activity_ms) {
    s_idle_since = 0;
    s_activity_ms = activity_ms;
    return;
  }
  if (s_idle_since == 0)
    s_idle_since = now;
  if (idle && now - s_idle_since >= DEEP_IDLE_US) {
    esp_err_t error = power_manager_set_light_sleep(false);
    if (error != ESP_OK) {
      ESP_LOGW(
          TAG, "Deep sleep deferred: cannot disable automatic sleep (%s)", esp_err_to_name(error));
      led_signal_warning();
      s_idle_since = 0;
      return;
    }
    s_is_light_enabled = false;
    enter_deep_sleep();
    s_idle_since = 0;
  }
}
