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

#include "companion_session.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link.h"
#include "host_link_ble.h"
#include "host_link_sec.h"
#include "host_link_web.h"
#include "power_manager.h"
#include "sys_prio.h"

static const char *TAG = "COMPANION_SESSION";

#define SESSION_TASK_STACK        4096
#define SESSION_POLL_MS           200
#define SESSION_RESTART_WINDOW_US 30000000LL
#define SESSION_RESTART_CANCEL    0U
#define SESSION_RESTART_ARM       1U
#define SESSION_DEEP_SLEEP_ARM    2U
#define SESSION_POWER_OFF_ARM     3U
#define SESSION_C5_SYNC_ARM       4U
#define SESSION_C5_REBOOT_ARM     5U
#define SESSION_C5_DOWNLOAD_ARM   6U
#define SESSION_C5_CONSOLE_ARM    7U
#define SESSION_C5_UPDATE_ARM     8U

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static companion_session_snapshot_t s_snapshot;
static atomic_bool s_want_active;
static int64_t s_restart_deadline;
static uint8_t s_restart_action;
static bool s_deep_sleep_requested;
static bool s_power_off_requested;
static companion_c5_action_t s_c5_requested;

static void session_task(void *context);
static void set_state(companion_session_state_t state, esp_err_t error);

esp_err_t companion_session_start(companion_transport_t transport) {
  if (transport >= COMPANION_TRANSPORT_COUNT)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_snapshot.is_exclusive) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_restart_deadline = 0;
  s_deep_sleep_requested = false;
  s_power_off_requested = false;
  s_c5_requested = COMPANION_C5_ACTION_NONE;
  s_snapshot = (companion_session_snapshot_t){
      .transport = transport, .state = COMPANION_SESSION_STARTING, .is_exclusive = true};
  atomic_store(&s_want_active, true);
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(session_task,
                              "companion",
                              SESSION_TASK_STACK,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    atomic_store(&s_want_active, false);
    portENTER_CRITICAL(&s_lock);
    s_snapshot.is_exclusive = false;
    s_snapshot.state = COMPANION_SESSION_ERROR;
    s_snapshot.error = ESP_ERR_NO_MEM;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Cannot allocate Companion session task");
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

void companion_session_stop(void) {
  portENTER_CRITICAL(&s_lock);
  s_restart_deadline = 0;
  s_deep_sleep_requested = false;
  s_power_off_requested = false;
  s_c5_requested = COMPANION_C5_ACTION_NONE;
  portEXIT_CRITICAL(&s_lock);
  atomic_store(&s_want_active, false);
}

uint8_t companion_session_restart_handle(uint16_t command,
                                         const uint8_t *payload,
                                         uint16_t length,
                                         uint8_t *out,
                                         uint16_t capacity,
                                         uint16_t *out_length) {
  (void)out;
  (void)capacity;
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command != SPI_ID_HOST_SESSION_RESTART || payload == NULL || length != 1 ||
      payload[0] > SESSION_C5_UPDATE_ARM)
    return SPI_STATUS_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool can_request = s_snapshot.is_exclusive && s_snapshot.state == COMPANION_SESSION_CONNECTED &&
                     atomic_load(&s_want_active);
  if (can_request) {
    s_restart_action = payload[0];
    s_restart_deadline =
        payload[0] == SESSION_RESTART_CANCEL ? 0 : esp_timer_get_time() + SESSION_RESTART_WINDOW_US;
  }
  portEXIT_CRITICAL(&s_lock);
  return can_request ? SPI_STATUS_OK : SPI_STATUS_BUSY;
}

bool companion_session_take_deep_sleep_request(void) {
  portENTER_CRITICAL(&s_lock);
  bool requested = s_deep_sleep_requested && !s_snapshot.is_exclusive;
  if (requested)
    s_deep_sleep_requested = false;
  portEXIT_CRITICAL(&s_lock);
  return requested;
}

bool companion_session_take_power_off_request(void) {
  portENTER_CRITICAL(&s_lock);
  bool requested = s_power_off_requested && !s_snapshot.is_exclusive;
  if (requested)
    s_power_off_requested = false;
  portEXIT_CRITICAL(&s_lock);
  return requested;
}

companion_c5_action_t companion_session_take_c5_request(void) {
  portENTER_CRITICAL(&s_lock);
  companion_c5_action_t action =
      s_snapshot.is_exclusive ? COMPANION_C5_ACTION_NONE : s_c5_requested;
  if (!s_snapshot.is_exclusive)
    s_c5_requested = COMPANION_C5_ACTION_NONE;
  portEXIT_CRITICAL(&s_lock);
  return action;
}

void companion_session_get(companion_session_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_snapshot = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
}

bool companion_session_is_exclusive(void) {
  portENTER_CRITICAL(&s_lock);
  bool is_exclusive = s_snapshot.is_exclusive;
  portEXIT_CRITICAL(&s_lock);
  return is_exclusive;
}

static void set_state(companion_session_state_t state, esp_err_t error) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot.state = state;
  s_snapshot.error = error;
  portEXIT_CRITICAL(&s_lock);
}

static void session_task(void *context) {
  (void)context;
  companion_session_snapshot_t snapshot;
  companion_session_get(&snapshot);
  bool should_restart = false;
  bool has_power = false, has_ble_reservation = false, has_ble = false, has_web = false;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  has_power = true;
  if (snapshot.transport == COMPANION_TRANSPORT_BLE) {
    error = host_link_ble_init();
    if (error != ESP_OK)
      goto cleanup;
    if (host_link_ble_is_active() || !host_link_ble_reserve()) {
      error = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    has_ble_reservation = true;
    has_ble = true;
    error = host_link_ble_start();
  } else {
    error = host_link_web_start();
    has_web = error == ESP_OK;
  }
  if (error != ESP_OK)
    goto cleanup;
  ESP_LOGI(TAG,
           "%s Companion session started",
           snapshot.transport == COMPANION_TRANSPORT_WEB ? "Web" : "BLE");
  while (atomic_load(&s_want_active)) {
    bool is_connected;
    if (has_web) {
      host_link_web_snapshot_t web;
      host_link_web_get_snapshot(&web);
      if (!web.is_worker_active) {
        error = web.error == ESP_OK ? ESP_ERR_INVALID_STATE : web.error;
        break;
      }
      portENTER_CRITICAL(&s_lock);
      memcpy(s_snapshot.address, web.address, sizeof(s_snapshot.address));
      portEXIT_CRITICAL(&s_lock);
      is_connected = web.state == HOST_LINK_WEB_CONNECTED;
      if (web.state == HOST_LINK_WEB_STARTING) {
        vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
        continue;
      }
      if (web.state == HOST_LINK_WEB_STOPPING) {
        set_state(COMPANION_SESSION_STOPPING, web.error);
        vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
        continue;
      }
    } else {
      is_connected = host_link_ble_is_connected() && host_link_is_ble_transport() &&
                     host_link_sec_is_authenticated();
    }
    portENTER_CRITICAL(&s_lock);
    if (s_restart_deadline != 0 && esp_timer_get_time() >= s_restart_deadline)
      s_restart_deadline = 0;
    should_restart = s_restart_deadline != 0 && !is_connected;
    portEXIT_CRITICAL(&s_lock);
    if (should_restart)
      break;
    set_state(is_connected ? COMPANION_SESSION_CONNECTED : COMPANION_SESSION_WAITING, ESP_OK);
    vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
  }
cleanup:
  atomic_store(&s_want_active, false);
  set_state(COMPANION_SESSION_STOPPING, error);
  if (has_web) {
    host_link_web_stop();
    while (host_link_web_is_active())
      vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
  }
  if (has_ble) {
    esp_err_t stop_error;
    do {
      stop_error = host_link_ble_stop();
      if (stop_error != ESP_OK) {
        set_state(COMPANION_SESSION_STOPPING, stop_error);
        vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
      }
    } while (stop_error != ESP_OK);
  }
  if (has_ble_reservation) {
    while (!host_link_ble_unreserve())
      vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
  }
  if (has_power) {
    esp_err_t release_error;
    do {
      release_error = power_manager_no_sleep_release();
      if (release_error != ESP_OK) {
        set_state(COMPANION_SESSION_STOPPING, release_error);
        vTaskDelay(pdMS_TO_TICKS(SESSION_POLL_MS));
      }
    } while (release_error != ESP_OK);
  }
  portENTER_CRITICAL(&s_lock);
  should_restart = should_restart && s_restart_deadline != 0;
  uint8_t action = s_restart_action;
  s_deep_sleep_requested = should_restart && action == SESSION_DEEP_SLEEP_ARM && error == ESP_OK;
  s_power_off_requested = should_restart && action == SESSION_POWER_OFF_ARM && error == ESP_OK;
  s_c5_requested = COMPANION_C5_ACTION_NONE;
  if (should_restart && error == ESP_OK) {
    switch (action) {
      case SESSION_C5_SYNC_ARM:
        s_c5_requested = COMPANION_C5_ACTION_SYNC;
        break;
      case SESSION_C5_REBOOT_ARM:
        s_c5_requested = COMPANION_C5_ACTION_REBOOT;
        break;
      case SESSION_C5_DOWNLOAD_ARM:
        s_c5_requested = COMPANION_C5_ACTION_DOWNLOAD;
        break;
      case SESSION_C5_CONSOLE_ARM:
        s_c5_requested = COMPANION_C5_ACTION_CONSOLE;
        break;
      case SESSION_C5_UPDATE_ARM:
        s_c5_requested = COMPANION_C5_ACTION_UPDATE;
        break;
      default:
        break;
    }
  }
  s_restart_deadline = 0;
  portEXIT_CRITICAL(&s_lock);
  if (should_restart && action == SESSION_RESTART_ARM && error == ESP_OK) {
    ESP_LOGI(TAG, "Companion cleanup complete; restarting P4");
    esp_restart();
  }
  portENTER_CRITICAL(&s_lock);
  s_snapshot.is_exclusive = false;
  s_snapshot.state = error == ESP_OK ? COMPANION_SESSION_IDLE : COMPANION_SESSION_ERROR;
  s_snapshot.error = error;
  portEXIT_CRITICAL(&s_lock);
  if (error == ESP_OK)
    ESP_LOGI(TAG, "Companion session stopped; local controls released");
  else
    ESP_LOGW(TAG, "Companion session stopped: %s", esp_err_to_name(error));
  vTaskDelete(NULL);
}
