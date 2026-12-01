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

#include "usb_app_session.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb_app_host.h"
#include "battery_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "led_control.h"
#include "power_manager.h"
#include "sys_prio.h"
#include "tusb_desc.h"
#define SESSION_STACK             6144U
#define SESSION_LOCK_MS           20U
#define SESSION_STEP_MS           1U
#define SESSION_WAIT_MS           50U
#define SESSION_STOP_MS           20U
#define SESSION_POWER_SETTLE_MS   350U
#define SESSION_DEFAULT_MA        500U
#define SESSION_MAX_MA            1500U
#define SESSION_MIN_BATTERY_MV    3300U
#define SESSION_POWER_INTERVAL_US 1000000LL
static const char *TAG = "USB_APP_SESSION";
static StaticSemaphore_t s_mutex_storage;
static SemaphoreHandle_t s_mutex;
static portMUX_TYPE s_init_lock = portMUX_INITIALIZER_UNLOCKED;
static void *s_owner;
static uint32_t s_session, s_sequence;
static bool s_done;
static atomic_bool s_stop;
static usb_app_host_t *s_host;
static tos_usb_config_t s_config;
static tos_usb_snapshot_t s_snapshot;
static const char *s_failure_stage = "Starting USB";
static void init_lock(void) {
  portENTER_CRITICAL(&s_init_lock);
  if (!s_mutex)
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_storage);
  portEXIT_CRITICAL(&s_init_lock);
}
static void lock(void) {
  xSemaphoreTake(s_mutex, portMAX_DELAY);
}
static void unlock(void) {
  xSemaphoreGive(s_mutex);
}
static esp_err_t acquire(void *owner, uint32_t session) {
  init_lock();
  if (!owner || !session)
    return ESP_ERR_INVALID_ARG;
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(SESSION_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  if (s_owner != owner || s_session != session) {
    unlock();
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}
static void publish(uint32_t state, esp_err_t error) {
  lock();
  s_snapshot.state = state;
  s_snapshot.error = error;
  unlock();
}
static esp_err_t settle_power(void) {
  for (uint32_t elapsed_ms = 0; elapsed_ms < SESSION_POWER_SETTLE_MS;
       elapsed_ms += SESSION_WAIT_MS) {
    if (atomic_load(&s_stop))
      return ESP_OK;
    vTaskDelay(pdMS_TO_TICKS(SESSION_WAIT_MS));
    bool is_attached = false;
    esp_err_t error = husb320_host_attached(&is_attached);
    if (error != ESP_OK)
      return error;
    if (!is_attached)
      return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

static void worker(void *unused) {
  (void)unused;
  bool awake = false, claimed = false, role = false, powered = false;
  const char *stage = "Power lease";
  usb_app_host_t *host = NULL;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  awake = true;
  stage = "USB ownership";
  claimed = busb_host_claim();
  if (!claimed) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  publish(TOS_USB_UNPLUG, ESP_OK);
  while (!atomic_load(&s_stop)) {
    battery_snapshot_t battery = {0};
    if (battery_service_get(&battery) && battery.valid && !battery.vbus_present)
      break;
    vTaskDelay(pdMS_TO_TICKS(SESSION_WAIT_MS));
  }
  if (atomic_load(&s_stop))
    goto cleanup;
  stage = "USB-C host role";
  error = husb320_set_host_mode(true);
  role = husb320_host_mode();
  if (error != ESP_OK)
    goto cleanup;
  stage = "USB-C attachment";
  publish(TOS_USB_WAITING, ESP_OK);
  while (!atomic_load(&s_stop)) {
    bool is_attached = false;
    error = husb320_host_attached(&is_attached);
    if (error != ESP_OK)
      goto cleanup;
    if (is_attached)
      break;
    vTaskDelay(pdMS_TO_TICKS(SESSION_WAIT_MS));
  }
  if (atomic_load(&s_stop))
    goto cleanup;
  stage = "USB power output";
  powered = true;
  error = bq25896_host_power_with_limit(true, s_config.current_ma);
  if (error != ESP_OK)
    goto cleanup;
  stage = "USB power stabilization";
  ESP_LOGI(TAG,
           "USB boost enabled; limit=%u mA; settling for %u ms before host start",
           (unsigned)s_config.current_ma,
           (unsigned)SESSION_POWER_SETTLE_MS);
  error = settle_power();
  if (error != ESP_OK || atomic_load(&s_stop))
    goto cleanup;
  stage = "USB routing";
  error = usb_mux_set_host(true);
  if (error != ESP_OK)
    goto cleanup;
  stage = "USB host driver";
  error = usb_app_host_create(&s_config, &host);
  if (error != ESP_OK)
    goto cleanup;
  lock();
  s_host = host;
  unlock();
  publish(TOS_USB_WAITING, ESP_OK);
  int64_t next_power = 0;
  bool reported = false;
  while (!atomic_load(&s_stop)) {
    stage = "USB enumeration / transport";
    lock();
    usb_app_host_step(host);
    usb_app_host_snapshot(host, &s_snapshot);
    error = s_snapshot.error;
    if (error == ESP_OK)
      s_snapshot.state = s_snapshot.device_count ? TOS_USB_READY : TOS_USB_WAITING;
    bool ready = s_snapshot.device_count != 0;
    unlock();
    if (error != ESP_OK)
      goto cleanup;
    if (ready && !reported) {
      ESP_LOGI(TAG, "USB device ready for application driver");
      led_signal_info();
      reported = true;
    }
    if (!ready)
      reported = false;
    int64_t now = esp_timer_get_time();
    if (now >= next_power) {
      bool attached = false;
      stage = "USB-C attachment";
      error = husb320_host_attached(&attached);
      if (error != ESP_OK)
        goto cleanup;
      if (attached && !powered) {
        stage = "USB power output";
        powered = true;
        error = bq25896_host_power_with_limit(true, s_config.current_ma);
        if (error != ESP_OK)
          goto cleanup;
        stage = "USB power stabilization";
        error = settle_power();
        if (error != ESP_OK || atomic_load(&s_stop))
          goto cleanup;
      }
      if (!attached && powered) {
        stage = "USB power off";
        error = bq25896_host_power(false);
        if (error != ESP_OK)
          goto cleanup;
        powered = false;
      }
      if (powered) {
        battery_charge_snapshot_t battery = {0};
        const char *reason = NULL;
        if (!usb_mux_is_native())
          reason = "USB routing lost";
        else if (!battery_service_get_charge(&battery) || !battery.valid)
          reason = "Battery telemetry unavailable";
        else if (!battery.charger.adc_valid)
          reason = "Battery ADC unavailable";
        else if (battery.charger.vbat_mv < SESSION_MIN_BATTERY_MV)
          reason = "Battery voltage too low";
        else if (battery.charger.boost_fault)
          reason = "USB boost fault";
        else if (battery.charger.thermal_regulation)
          reason = "USB thermal limit";
        if (reason) {
          stage = reason;
          ESP_LOGE(TAG,
                   "Power guard: %s; valid=%d adc=%d VBAT=%u mV boost=%d thermal=%d",
                   reason,
                   battery.valid,
                   battery.charger.adc_valid,
                   (unsigned)battery.charger.vbat_mv,
                   battery.charger.boost_fault,
                   battery.charger.thermal_regulation);
          error = ESP_ERR_INVALID_STATE;
          goto cleanup;
        }
      }
      next_power = now + SESSION_POWER_INTERVAL_US;
    }
    vTaskDelay(pdMS_TO_TICKS(SESSION_STEP_MS) ? pdMS_TO_TICKS(SESSION_STEP_MS) : 1);
  }
cleanup:
  lock();
  s_host = NULL;
  s_failure_stage = stage;
  unlock();
  publish(error == ESP_OK ? TOS_USB_STOPPING : TOS_USB_ERROR, error);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "USB session stopped at %s: %s", stage, esp_err_to_name(error));
    led_signal_error();
  }
  if (powered)
    while (bq25896_host_power(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SESSION_STOP_MS));
  if (host)
    while (usb_app_host_destroy(host) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SESSION_STOP_MS));
  if (claimed)
    while (usb_mux_set_host(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SESSION_STOP_MS));
  if (role)
    while (husb320_set_host_mode(false) != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(SESSION_STOP_MS));
  if (claimed)
    busb_host_release();
  if (awake)
    power_manager_no_sleep_release();
  lock();
  s_done = true;
  unlock();
  vTaskDelete(NULL);
}
esp_err_t
usb_app_session_start(void *owner, const tos_usb_config_t *config, uint32_t *out_session) {
  if (!owner || !config || !out_session)
    return ESP_ERR_INVALID_ARG;
  *out_session = 0;
  tos_usb_config_t options = *config;
  if (!options.current_ma)
    options.current_ma = SESSION_DEFAULT_MA;
  if (options.reserved || options.current_ma < SESSION_DEFAULT_MA ||
      options.current_ma > SESSION_MAX_MA ||
      (options.configuration && (!options.filter_vid || !options.filter_pid)))
    return ESP_ERR_INVALID_ARG;
  init_lock();
  lock();
  if (s_owner || s_sequence == UINT32_MAX) {
    unlock();
    return ESP_ERR_INVALID_STATE;
  }
  s_failure_stage = "Starting USB";
  s_owner = owner;
  s_session = ++s_sequence;
  s_config = options;
  s_done = false;
  atomic_store(&s_stop, false);
  s_snapshot = (tos_usb_snapshot_t){.state = TOS_USB_STARTING,
                                    .max_transfer_bytes = TOS_USB_MAX_BYTES,
                                    .max_jobs = TOS_USB_MAX_JOBS,
                                    .max_iso_packets = TOS_USB_MAX_ISO_PACKETS};
  if (xTaskCreatePinnedToCore(
          worker, "app_usb", SESSION_STACK, NULL, SYS_PRIO_SERVICE_HI, NULL, SYS_CORE_RADIO) !=
      pdPASS) {
    s_owner = NULL;
    s_done = true;
    unlock();
    ESP_LOGE(TAG, "Cannot create USB session worker");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  *out_session = s_session;
  unlock();
  return ESP_OK;
}
esp_err_t
usb_app_session_snapshot(void *owner, uint32_t session, tos_usb_snapshot_t *out_snapshot) {
  if (!out_snapshot)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = acquire(owner, session);
  if (error != ESP_OK)
    return error;
  *out_snapshot = s_snapshot;
  unlock();
  return ESP_OK;
}
esp_err_t
usb_app_session_diagnostics(void *owner, uint32_t session, char *out_stage, uint32_t capacity) {
  if (!out_stage || !capacity)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = acquire(owner, session);
  if (error != ESP_OK)
    return error;
  size_t length = strlen(s_failure_stage);
  if (length >= capacity)
    length = capacity - 1;
  memcpy(out_stage, s_failure_stage, length);
  out_stage[length] = '\0';
  unlock();
  return ESP_OK;
}
esp_err_t usb_app_session_submit(void *owner,
                                 uint32_t session,
                                 const tos_usb_request_t *request,
                                 const void *data,
                                 uint32_t size,
                                 uint32_t *out_ticket) {
  if (out_ticket)
    *out_ticket = 0;
  esp_err_t error = acquire(owner, session);
  if (error != ESP_OK)
    return error;
  error = s_host && !atomic_load(&s_stop)
              ? usb_app_host_submit(s_host, request, data, size, out_ticket)
              : ESP_ERR_INVALID_STATE;
  unlock();
  return error;
}
esp_err_t usb_app_session_collect(void *owner,
                                  uint32_t session,
                                  uint32_t ticket,
                                  tos_usb_result_t *out_result,
                                  void *data,
                                  uint32_t capacity) {
  esp_err_t error = acquire(owner, session);
  if (error != ESP_OK)
    return error;
  error = s_host ? usb_app_host_collect(s_host, ticket, out_result, data, capacity)
                 : ESP_ERR_INVALID_STATE;
  unlock();
  return error;
}
esp_err_t usb_app_session_cancel(void *owner, uint32_t session, uint32_t ticket) {
  esp_err_t error = acquire(owner, session);
  if (error != ESP_OK)
    return error;
  error = s_host ? usb_app_host_cancel(s_host, ticket) : ESP_ERR_INVALID_STATE;
  unlock();
  return error;
}
esp_err_t usb_app_session_stop(void *owner, uint32_t session) {
  esp_err_t error = acquire(owner, session);
  if (error != ESP_OK)
    return error;
  atomic_store(&s_stop, true);
  if (s_done) {
    s_owner = NULL;
    s_session = 0;
    error = ESP_OK;
  } else
    error = ESP_ERR_TIMEOUT;
  unlock();
  return error;
}
void usb_app_session_cancel_owner(void *owner) {
  init_lock();
  for (;;) {
    lock();
    uint32_t session = owner && s_owner == owner ? s_session : 0;
    unlock();
    if (!session || usb_app_session_stop(owner, session) == ESP_OK)
      return;
    vTaskDelay(pdMS_TO_TICKS(SESSION_STOP_MS));
  }
}
