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

#include "tracker_detector.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include "host/ble_hs.h"

#include "bluetooth_service.h"

static const char *TAG = "TRACKER_DETECTOR";

#define TRACKER_TASK_STACK_SIZE  4096
#define TRACKER_TASK_PRIORITY    SYS_PRIO_SERVICE_HI
#define TRACKER_TIMEOUT_MS       30000
#define TRACKER_POLL_DELAY_MS    1000
#define TRACKER_STOP_TIMEOUT_MS  3000
#define TRACKER_MUTEX_TIMEOUT_MS 100
#define TRACKER_MUTEX_POLL_MS    500
#define TRACKER_MUTEX_CLEAR_MS   200
#define TRACKER_TYPE_STR_MAX_LEN 16
#define USEC_PER_MSEC            1000

#define MFG_ID_APPLE   0x004C
#define MFG_ID_SAMSUNG 0x0075
#define MFG_ID_TILE    0x0059

static tracker_detector_record_t *s_found_trackers = NULL;
static uint16_t s_tracker_count = 0;
static atomic_bool s_is_running = false;

static TaskHandle_t s_tracker_task_handle = NULL;
static StaticSemaphore_t s_exit_storage;
static SemaphoreHandle_t s_exit_sem = NULL;
static SemaphoreHandle_t s_list_mutex = NULL;

static tracker_detector_type_t identify_tracker(const uint8_t *mfg_data, uint8_t len);
static const char *get_type_str(tracker_detector_type_t type);
static void scanner_callback(
    const uint8_t *addr, uint8_t addr_type, int rssi, const uint8_t *data, uint16_t len);
static void monitor_task(void *pvParameters);

bool tracker_detector_start(void) {
  if (s_tracker_task_handle != NULL) {
    if (s_is_running)
      return false;
    tracker_detector_stop();
    if (s_tracker_task_handle != NULL)
      return false;
  }
  if (s_list_mutex == NULL)
    s_list_mutex = xSemaphoreCreateMutex();
  if (s_list_mutex == NULL) {
    ESP_LOGE(TAG, "Failed to create results mutex");
    goto cleanup;
  }
  if (s_exit_sem == NULL)
    s_exit_sem = xSemaphoreCreateBinaryStatic(&s_exit_storage);
  if (s_exit_sem == NULL) {
    ESP_LOGE(TAG, "Failed to create task completion semaphore");
    goto cleanup;
  }
  if (s_found_trackers == NULL) {
    s_found_trackers = heap_caps_calloc(TRACKER_DETECTOR_MAX_RESULTS,
                                        sizeof(*s_found_trackers),
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_found_trackers == NULL) {
      ESP_LOGE(TAG, "Failed to allocate results in PSRAM");
      goto cleanup;
    }
  }
  if (xSemaphoreTake(s_list_mutex, pdMS_TO_TICKS(TRACKER_MUTEX_CLEAR_MS)) != pdTRUE) {
    ESP_LOGE(TAG, "Cannot reset detector results");
    goto cleanup;
  }
  s_tracker_count = 0;
  xSemaphoreGive(s_list_mutex);
  xSemaphoreTake(s_exit_sem, 0);
  s_is_running = true;
  if (xTaskCreatePinnedToCoreWithCaps(monitor_task,
                                      "tracker_task",
                                      TRACKER_TASK_STACK_SIZE,
                                      NULL,
                                      TRACKER_TASK_PRIORITY,
                                      &s_tracker_task_handle,
                                      SYS_CORE_MAIN,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    ESP_LOGE(TAG, "Failed to allocate detector task");
    goto cleanup;
  }
  return true;
cleanup:
  s_is_running = false;
  return false;
}

void tracker_detector_stop(void) {
  s_is_running = false;
  if (s_tracker_task_handle == NULL)
    return;
  if (xSemaphoreTake(s_exit_sem, pdMS_TO_TICKS(TRACKER_STOP_TIMEOUT_MS)) != pdTRUE) {
    ESP_LOGE(TAG, "Detector is still stopping");
    return;
  }
  vTaskDeleteWithCaps(s_tracker_task_handle);
  s_tracker_task_handle = NULL;
}

tracker_detector_record_t *tracker_detector_get_results(uint16_t *out_count) {
  *out_count = s_tracker_count;
  return s_found_trackers;
}

esp_err_t tracker_detector_snapshot(tracker_detector_record_t *out_records,
                                    uint16_t capacity,
                                    uint16_t *out_count,
                                    bool *out_is_running) {
  if (out_count == NULL || out_is_running == NULL || (capacity != 0 && out_records == NULL))
    return ESP_ERR_INVALID_ARG;
  *out_count = 0;
  *out_is_running = false;
  if (s_list_mutex == NULL)
    return ESP_OK;
  if (xSemaphoreTake(s_list_mutex, pdMS_TO_TICKS(TRACKER_MUTEX_TIMEOUT_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t error = ESP_OK;
  *out_count = s_tracker_count;
  *out_is_running = atomic_load(&s_is_running);
  if (s_tracker_count > capacity) {
    error = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }
  if (s_tracker_count != 0)
    memcpy(out_records, s_found_trackers, s_tracker_count * sizeof(*out_records));
cleanup:
  xSemaphoreGive(s_list_mutex);
  return error;
}

void tracker_detector_clear_results(void) {
  if (s_list_mutex != NULL &&
      xSemaphoreTake(s_list_mutex, pdMS_TO_TICKS(TRACKER_MUTEX_CLEAR_MS)) == pdTRUE) {
    s_tracker_count = 0;
    xSemaphoreGive(s_list_mutex);
  }
}

static tracker_detector_type_t identify_tracker(const uint8_t *mfg_data, uint8_t len) {
  if (len < 2)
    return TRACKER_DETECTOR_TYPE_UNKNOWN;
  uint16_t mfg_id = (uint16_t)mfg_data[0] | ((uint16_t)mfg_data[1] << 8);

  if (mfg_id == MFG_ID_APPLE) {
    if (len > 2) {
      uint8_t type = mfg_data[2];
      if (type == 0x12 || type == 0x10 || type == 0x07 || type == 0x05)
        return TRACKER_DETECTOR_TYPE_AIRTAG;
    }
    return TRACKER_DETECTOR_TYPE_AIRTAG;
  }
  if (mfg_id == MFG_ID_SAMSUNG)
    return TRACKER_DETECTOR_TYPE_SMARTTAG;
  if (mfg_id == MFG_ID_TILE)
    return TRACKER_DETECTOR_TYPE_TILE;

  return TRACKER_DETECTOR_TYPE_UNKNOWN;
}

static const char *get_type_str(tracker_detector_type_t type) {
  switch (type) {
    case TRACKER_DETECTOR_TYPE_AIRTAG:
      return "AirTag (Apple)";
    case TRACKER_DETECTOR_TYPE_SMARTTAG:
      return "SmartTag (Samsung)";
    case TRACKER_DETECTOR_TYPE_TILE:
      return "Tile";
    default:
      return "Unknown";
  }
}

static void scanner_callback(
    const uint8_t *addr, uint8_t addr_type, int rssi, const uint8_t *data, uint16_t len) {
  struct ble_hs_adv_fields fields;
  if (ble_hs_adv_parse_fields(&fields, data, len) != 0)
    return;

  if (fields.mfg_data != NULL && fields.mfg_data_len >= 2) {
    tracker_detector_type_t type = identify_tracker(fields.mfg_data, fields.mfg_data_len);

    if (type != TRACKER_DETECTOR_TYPE_UNKNOWN) {
      if (xSemaphoreTake(s_list_mutex, pdMS_TO_TICKS(TRACKER_MUTEX_TIMEOUT_MS)) == pdTRUE) {
        bool is_found = false;
        for (int i = 0; i < s_tracker_count; i++) {
          if (memcmp(s_found_trackers[i].addr.val, addr, 6) == 0) {
            s_found_trackers[i].rssi = rssi;
            s_found_trackers[i].last_seen = (uint32_t)(esp_timer_get_time() / USEC_PER_MSEC);
            if (s_found_trackers[i].type == TRACKER_DETECTOR_TYPE_UNKNOWN &&
                type != TRACKER_DETECTOR_TYPE_UNKNOWN) {
              s_found_trackers[i].type = type;
              strncpy(
                  s_found_trackers[i].type_str, get_type_str(type), TRACKER_TYPE_STR_MAX_LEN - 1);
            }
            is_found = true;
            break;
          }
        }

        if (!is_found && s_tracker_count < TRACKER_DETECTOR_MAX_RESULTS) {
          tracker_detector_record_t *rec = &s_found_trackers[s_tracker_count];
          memcpy(rec->addr.val, addr, 6);
          rec->addr.type = addr_type;
          rec->rssi = rssi;
          rec->type = type;
          strncpy(rec->type_str, get_type_str(type), TRACKER_TYPE_STR_MAX_LEN - 1);
          rec->type_str[TRACKER_TYPE_STR_MAX_LEN - 1] = '\0';
          rec->last_seen = (uint32_t)(esp_timer_get_time() / USEC_PER_MSEC);
          int copy_len = (fields.mfg_data_len > TRACKER_DETECTOR_PAYLOAD_SAMPLE_SIZE)
                             ? TRACKER_DETECTOR_PAYLOAD_SAMPLE_SIZE
                             : fields.mfg_data_len;
          memcpy(rec->payload_sample, fields.mfg_data, copy_len);
          s_tracker_count++;
          ESP_LOGI(TAG, "Tracker Found: %s RSSI: %d", rec->type_str, rec->rssi);
        }
        xSemaphoreGive(s_list_mutex);
      }
    }
  }
}

static void monitor_task(void *pvParameters) {
  esp_err_t err = bluetooth_service_start_sniffer(scanner_callback);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Cannot start detector: %s", esp_err_to_name(err));
    goto cleanup;
  }
  while (s_is_running) {
    if (xSemaphoreTake(s_list_mutex, pdMS_TO_TICKS(TRACKER_MUTEX_POLL_MS)) == pdTRUE) {
      uint32_t now = (uint32_t)(esp_timer_get_time() / USEC_PER_MSEC);
      for (int i = 0; i < s_tracker_count;) {
        if ((now - s_found_trackers[i].last_seen) > TRACKER_TIMEOUT_MS) {
          if (i < s_tracker_count - 1) {
            memmove(&s_found_trackers[i],
                    &s_found_trackers[i + 1],
                    sizeof(tracker_detector_record_t) * (s_tracker_count - 1 - i));
          }
          s_tracker_count--;
        } else {
          i++;
        }
      }
      xSemaphoreGive(s_list_mutex);
    }
    vTaskDelay(pdMS_TO_TICKS(TRACKER_POLL_DELAY_MS));
  }
  bluetooth_service_stop_sniffer();
cleanup:
  s_is_running = false;
  xSemaphoreGive(s_exit_sem);
  vTaskSuspend(NULL);
}
