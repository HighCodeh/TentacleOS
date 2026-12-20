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

#include "time_sync.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "led_control.h"
#include "power_manager.h"
#include "spi_bridge.h"
#include "sys_prio.h"
#include "sys_time.h"

#define TASK_STACK_BYTES   4096U
#define WORKER_INTERVAL_MS 1000U
#define POLL_INTERVAL_US   INT64_C(30000000)
#define SYNC_DEADLINE_US   INT64_C(60000000)
#define CLOCK_REFRESH_US   INT64_C(900000000)
#define SAMPLE_MAX_AGE_SEC 7200U
#define REQUEST_TIMEOUT_MS 1000U
#define REQUEST_MAX_US     INT64_C(2000000)
#define NTP_STATUS_SIZE    24U
#define PREFS_VERSION      1U
#define PREFS_SIZE         (4U + TIME_ZONE_NAME_MAX + 1U)
#define PREFS_NAMESPACE    "systime"
#define PREFS_KEY          "preferences"
#define EPOCH_MIN          UINT64_C(1735689600)
#define EPOCH_MAX          UINT64_C(4102444799)
#define BYTE_BITS          8U

typedef enum { JOB_NONE, JOB_SAVE, JOB_SYNC, JOB_MANUAL, JOB_RELOAD, JOB_COUNT } time_sync_job_t;

static const char *TAG = "TIME_SYNC";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static time_sync_snapshot_t s_snapshot = {.preferences = {.is_automatic = true}};
static bool s_is_started;
static time_sync_job_t s_job;
static time_sync_preferences_t s_pending_preferences;
static time_t s_pending_epoch;

static void worker(void *argument);
static esp_err_t admit(time_sync_job_t job,
                       const time_sync_preferences_t *preferences,
                       time_t epoch,
                       uint32_t *out_ticket);
static esp_err_t load_preferences(time_sync_preferences_t *out_preferences);
static esp_err_t save_preferences(const time_sync_preferences_t *preferences);
static esp_err_t apply_zone(uint8_t zone);
static esp_err_t
poll_network(time_sync_snapshot_t *snapshot, bool fresh, int64_t *last_apply, bool apply_now);
static uint64_t read_value(const uint8_t *data, size_t length);

esp_err_t time_sync_start(void) {
  portENTER_CRITICAL(&s_lock);
  if (s_is_started) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
  }
  s_is_started = true;
  s_snapshot.is_busy = true;
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(worker,
                              "clock_sync",
                              TASK_STACK_BYTES,
                              NULL,
                              SYS_PRIO_BACKGROUND_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_is_started = false;
    s_snapshot.is_busy = false;
    s_snapshot.error = ESP_ERR_NO_MEM;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Cannot allocate clock worker");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t time_sync_save(const time_sync_preferences_t *preferences, uint32_t *out_ticket) {
  if (preferences == NULL || preferences->region >= TIME_REGION_COUNT ||
      preferences->zone >= TIME_ZONE_COUNT)
    return ESP_ERR_INVALID_ARG;
  return admit(JOB_SAVE, preferences, 0, out_ticket);
}

esp_err_t time_sync_request(uint32_t *out_ticket) {
  return admit(JOB_SYNC, NULL, 0, out_ticket);
}

esp_err_t time_sync_manual(time_t epoch, uint32_t *out_ticket) {
  if (epoch < (time_t)EPOCH_MIN || epoch > (time_t)EPOCH_MAX)
    return ESP_ERR_INVALID_ARG;
  return admit(JOB_MANUAL, NULL, epoch, out_ticket);
}

esp_err_t time_sync_reload(uint32_t *out_ticket) {
  return admit(JOB_RELOAD, NULL, 0, out_ticket);
}

void time_sync_snapshot(time_sync_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_snapshot = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
  out_snapshot->is_synchronized = sys_time_state() == SYS_TIME_STATE_SYNCED;
  out_snapshot->source = (uint8_t)sys_time_source();
}

static esp_err_t admit(time_sync_job_t job,
                       const time_sync_preferences_t *preferences,
                       time_t epoch,
                       uint32_t *out_ticket) {
  if (out_ticket == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_ticket = 0;
  esp_err_t result = time_sync_start();
  if (result != ESP_OK)
    return result;
  portENTER_CRITICAL(&s_lock);
  if (s_snapshot.is_busy || s_job != JOB_NONE || (!s_snapshot.is_ready && job != JOB_RELOAD) ||
      (job == JOB_SYNC && !s_snapshot.preferences.is_automatic)) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_job = job;
  if (preferences != NULL)
    s_pending_preferences = *preferences;
  s_pending_epoch = epoch;
  if (++s_snapshot.ticket == 0)
    ++s_snapshot.ticket;
  s_snapshot.is_busy = true;
  s_snapshot.error = ESP_OK;
  *out_ticket = s_snapshot.ticket;
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}

static void worker(void *argument) {
  (void)argument;
  time_sync_snapshot_t state = {.preferences = {.is_automatic = true}};
  state.error = load_preferences(&state.preferences);
  state.is_ready = state.error == ESP_OK;
  if (state.is_ready) {
    state.error = apply_zone(state.preferences.zone);
    state.is_ready = state.error == ESP_OK;
  }
  int64_t last_poll = -POLL_INTERVAL_US;
  int64_t last_apply = -CLOCK_REFRESH_US;
  bool has_power = false;
  bool has_sync_requested = false;
  int64_t sync_deadline = 0;
  for (;;) {
    portENTER_CRITICAL(&s_lock);
    time_sync_job_t job = s_job;
    time_sync_preferences_t requested = s_pending_preferences;
    time_t epoch = s_pending_epoch;
    uint32_t ticket = s_snapshot.ticket;
    portEXIT_CRITICAL(&s_lock);
    bool should_poll = state.is_ready && (state.preferences.is_automatic || last_poll < 0) &&
                       esp_timer_get_time() - last_poll >= POLL_INTERVAL_US;
    if (has_power) {
      esp_err_t released = power_manager_no_sleep_release();
      if (released == ESP_OK)
        has_power = false;
      else
        state.error = released;
    }
    if (!has_power && (job != JOB_NONE || should_poll)) {
      bool wait_for_sample = false;
      esp_err_t result = power_manager_no_sleep_acquire();
      if (result == ESP_OK) {
        has_power = true;
        switch (job) {
          case JOB_SAVE:
            result = apply_zone(requested.zone);
            if (result == ESP_OK)
              result = save_preferences(&requested);
            if (result == ESP_OK) {
              state.preferences = requested;
              last_apply = -CLOCK_REFRESH_US;
            } else if (apply_zone(state.preferences.zone) != ESP_OK) {
              state.is_ready = false;
            }
            break;
          case JOB_MANUAL:
            result = sys_time_set(epoch, SYS_TIME_SOURCE_MANUAL);
            last_apply = esp_timer_get_time();
            break;
          case JOB_RELOAD:
            result = load_preferences(&requested);
            if (result == ESP_OK)
              result = apply_zone(requested.zone);
            state.is_ready = result == ESP_OK;
            if (state.is_ready)
              state.preferences = requested;
            break;
          default:
            break;
        }
        if (state.is_ready && (should_poll || job == JOB_SYNC || job == JOB_SAVE)) {
          bool fresh = job == JOB_SYNC && !has_sync_requested;
          if (fresh)
            sync_deadline = esp_timer_get_time() + SYNC_DEADLINE_US;
          state.network_error = poll_network(&state, fresh, &last_apply, job == JOB_SYNC);
          if (job == JOB_SYNC) {
            has_sync_requested = true;
            wait_for_sample =
                state.network_error == ESP_ERR_NOT_FINISHED && esp_timer_get_time() < sync_deadline;
            if (state.network_error == ESP_ERR_NOT_FINISHED && !wait_for_sample)
              state.network_error = ESP_ERR_TIMEOUT;
          }
          last_poll = esp_timer_get_time();
          if (job == JOB_SYNC)
            result = state.network_error;
        }
        if (job != JOB_NONE && !wait_for_sample) {
          has_sync_requested = false;
          state.error = result;
          state.completed_ticket = ticket;
          if (result == ESP_OK) {
            ESP_LOGI(TAG, "Clock request completed");
            led_signal_info();
          } else {
            ESP_LOGW(TAG, "Clock request failed: %s", esp_err_to_name(result));
            led_signal_warning();
          }
        }
      } else if (job != JOB_NONE) {
        state.error = result;
        state.completed_ticket = ticket;
      }
      if (has_power) {
        esp_err_t released = power_manager_no_sleep_release();
        if (released == ESP_OK)
          has_power = false;
        else
          state.error = released;
      }
    }
    if (state.is_ready) {
      time_t now = sys_time_now();
      struct tm local;
      if (localtime_r(&now, &local) == NULL ||
          strftime(state.local_time, sizeof(state.local_time), "%Y-%m-%d %H:%M:%S", &local) == 0)
        state.local_time[0] = '\0';
    } else {
      state.local_time[0] = '\0';
    }
    state.stack_minimum = uxTaskGetStackHighWaterMark(NULL);
    portENTER_CRITICAL(&s_lock);
    if (job != JOB_NONE && state.completed_ticket == ticket)
      s_job = JOB_NONE;
    state.ticket = s_snapshot.ticket;
    state.is_busy = s_job != JOB_NONE || has_power;
    s_snapshot = state;
    portEXIT_CRITICAL(&s_lock);
    vTaskDelay(pdMS_TO_TICKS(WORKER_INTERVAL_MS));
  }
}

static esp_err_t apply_zone(uint8_t zone) {
  if (zone >= TIME_ZONE_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (setenv("TZ", TIME_ZONES[zone].rule, 1) != 0)
    return ESP_ERR_NO_MEM;
  tzset();
  return ESP_OK;
}

static esp_err_t load_preferences(time_sync_preferences_t *out_preferences) {
  nvs_handle_t handle;
  esp_err_t result = nvs_open(PREFS_NAMESPACE, NVS_READONLY, &handle);
  if (result == ESP_ERR_NVS_NOT_FOUND) {
    *out_preferences = (time_sync_preferences_t){.is_automatic = true};
    return ESP_OK;
  }
  if (result != ESP_OK)
    return result;
  uint8_t bytes[PREFS_SIZE] = {0};
  size_t length = sizeof(bytes);
  result = nvs_get_blob(handle, PREFS_KEY, bytes, &length);
  nvs_close(handle);
  if (result == ESP_ERR_NVS_NOT_FOUND) {
    *out_preferences = (time_sync_preferences_t){.is_automatic = true};
    return ESP_OK;
  }
  if (result != ESP_OK)
    return result;
  if (length != sizeof(bytes) || bytes[0] != PREFS_VERSION || bytes[1] > 1 ||
      bytes[2] >= TIME_REGION_COUNT || bytes[3] != 0 ||
      memchr(bytes + 4, 0, TIME_ZONE_NAME_MAX + 1) == NULL)
    return ESP_ERR_INVALID_RESPONSE;
  for (size_t zone = 0; zone < TIME_ZONE_COUNT; ++zone) {
    if (strcmp((const char *)bytes + 4, TIME_ZONES[zone].name) == 0) {
      *out_preferences = (time_sync_preferences_t){
          .is_automatic = bytes[1] != 0, .region = bytes[2], .zone = (uint8_t)zone};
      return ESP_OK;
    }
  }
  return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t save_preferences(const time_sync_preferences_t *preferences) {
  uint8_t bytes[PREFS_SIZE] = {PREFS_VERSION, preferences->is_automatic, preferences->region, 0};
  size_t length = strlen(TIME_ZONES[preferences->zone].name);
  if (length > TIME_ZONE_NAME_MAX)
    return ESP_ERR_INVALID_SIZE;
  memcpy(bytes + 4, TIME_ZONES[preferences->zone].name, length);
  nvs_handle_t handle;
  esp_err_t result = nvs_open(PREFS_NAMESPACE, NVS_READWRITE, &handle);
  if (result != ESP_OK)
    return result;
  result = nvs_set_blob(handle, PREFS_KEY, bytes, sizeof(bytes));
  if (result == ESP_OK)
    result = nvs_commit(handle);
  nvs_close(handle);
  return result;
}

static esp_err_t
poll_network(time_sync_snapshot_t *snapshot, bool fresh, int64_t *last_apply, bool apply_now) {
  snapshot->is_connected = false;
  snapshot->is_ntp_active = false;
  snapshot->sample_age = UINT32_MAX;
  if (!spi_bridge_is_alive())
    return ESP_ERR_INVALID_STATE;
  uint8_t request[] = {
      PREFS_VERSION, snapshot->preferences.is_automatic, snapshot->preferences.region, fresh};
  uint8_t response[NTP_STATUS_SIZE + 1];
  spi_header_t header = {0};
  int64_t started = esp_timer_get_time();
  esp_err_t result = spi_bridge_send_command(SPI_ID_TIME_NTP_CONFIG,
                                             request,
                                             sizeof(request),
                                             &header,
                                             response,
                                             sizeof(response),
                                             REQUEST_TIMEOUT_MS);
  if (result != ESP_OK)
    return result;
  if (header.length != NTP_STATUS_SIZE || response[0] != PREFS_VERSION ||
      response[1] != request[1] || response[2] != request[2] || response[3] > 1 ||
      response[4] > 1 || response[5] > 1 || response[6] != 0 || response[7] != 0)
    return ESP_ERR_INVALID_RESPONSE;
  snapshot->is_connected = response[3] != 0;
  snapshot->is_ntp_active = response[4] != 0;
  result = (esp_err_t)(int32_t)read_value(response + 20, sizeof(uint32_t));
  if (result != ESP_OK || !snapshot->preferences.is_automatic)
    return result;
  if (response[5] == 0)
    return snapshot->is_connected ? ESP_ERR_NOT_FINISHED : ESP_ERR_INVALID_STATE;
  uint64_t epoch = read_value(response + 8, sizeof(uint64_t));
  uint32_t age = (uint32_t)read_value(response + 16, sizeof(uint32_t));
  if (epoch < EPOCH_MIN || epoch > EPOCH_MAX || age > SAMPLE_MAX_AGE_SEC ||
      esp_timer_get_time() - started > REQUEST_MAX_US)
    return ESP_ERR_INVALID_RESPONSE;
  snapshot->sample_age = age;
  if (apply_now || esp_timer_get_time() - *last_apply >= CLOCK_REFRESH_US ||
      sys_time_state() != SYS_TIME_STATE_SYNCED) {
    result = sys_time_set((time_t)epoch, SYS_TIME_SOURCE_SNTP);
    *last_apply = esp_timer_get_time();
  }
  return result;
}

static uint64_t read_value(const uint8_t *data, size_t length) {
  uint64_t value = 0;
  for (size_t index = 0; index < length; ++index)
    value |= (uint64_t)data[index] << (BYTE_BITS * index);
  return value;
}
