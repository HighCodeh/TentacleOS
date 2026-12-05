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

#include "thermal_service.h"

#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "battery_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "led_control.h"
#include "power_manager.h"
#include "sys_prio.h"
#include "thermal_parser.h"
#include "tusb_desc.h"
#include "usb_thermal.h"

#define THERMAL_WORKER_STACK_BYTES 8192U
#define THERMAL_POLL_MS            10U
#define THERMAL_SNAPSHOT_WAIT_MS   100U
#define THERMAL_HOST_CURRENT_MA    500U
#define THERMAL_MIN_BATTERY_MV     3500U
#define THERMAL_ROLE_SETTLE_US     2000000LL
#define THERMAL_ROUTE_SETTLE_US    1000000LL
#define THERMAL_ENUM_TIMEOUT_US    15000000LL
#define THERMAL_FRAME_TIMEOUT_US   5000000LL
#define THERMAL_BATTERY_MAX_AGE_US 5000000LL
#define THERMAL_POWER_POLL_US      1000000LL
#define THERMAL_CC_POLL_US         100000LL
#define THERMAL_CC_RETRY_US        500000LL
#define THERMAL_FPS_WINDOW_US      1000000LL
#define THERMAL_US_PER_MS          1000LL
#define THERMAL_FPS_SCALE          1000000000LL
#define THERMAL_BLOCKS_PER_POLL    64U
#define THERMAL_CENTER_INDEX       ((THERMAL_HEIGHT / 2U) * THERMAL_WIDTH + THERMAL_WIDTH / 2U)

static const char *TAG = "THERMAL";
static portMUX_TYPE s_init_lock = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_mutex_storage;
static SemaphoreHandle_t s_mutex;
static EXT_RAM_BSS_ATTR thermal_snapshot_t s_snapshot;
static int64_t s_last_frame_us, s_rate_start_us;
static uint32_t s_rate_start_frames;
static atomic_bool s_is_running, s_should_stop;

static void ensure_mutex(void);
static void state(thermal_state_t value, esp_err_t error, const char *detail);
static void frame_received(const thermal_parser_frame_t *frame, void *ctx);
static void worker(void *arg);
static esp_err_t enter_source(void);
static esp_err_t route_host(void);
static void invalidate_frame(void);
static void cleanup_retry(esp_err_t (*operation)(void), const char *detail);
static esp_err_t power_off(void);
static esp_err_t restore_route(void);
static esp_err_t restore_role(void);

esp_err_t thermal_service_start(void) {
  usb_thermal_status_t usb;
  usb_thermal_get_status(&usb);
  if (usb.requires_restart)
    return ESP_ERR_INVALID_STATE;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_is_running, &expected, true))
    return ESP_ERR_INVALID_STATE;
  ensure_mutex();
  if (s_mutex == NULL) {
    atomic_store(&s_is_running, false);
    ESP_LOGE(TAG, "Cannot create snapshot lock");
    return ESP_ERR_NO_MEM;
  }
  atomic_store(&s_should_stop, false);
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  memset(&s_snapshot, 0, sizeof(s_snapshot));
  s_snapshot.width = THERMAL_WIDTH;
  s_snapshot.height = THERMAL_HEIGHT;
  s_snapshot.frame_age_ms = UINT32_MAX;
  s_last_frame_us = 0;
  s_rate_start_us = 0;
  s_rate_start_frames = 0;
  xSemaphoreGive(s_mutex);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "thermal",
                                      THERMAL_WORKER_STACK_BYTES,
                                      NULL,
                                      SYS_PRIO_SERVICE_LO,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create acquisition worker");
    state(THERMAL_STATE_ERROR, ESP_ERR_NO_MEM, "Cannot start camera worker");
    atomic_store(&s_is_running, false);
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

void thermal_service_stop(void) {
  atomic_store(&s_should_stop, true);
}

bool thermal_service_running(void) {
  return atomic_load(&s_is_running);
}

esp_err_t thermal_service_get(thermal_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return ESP_ERR_INVALID_ARG;
  ensure_mutex();
  if (s_mutex == NULL || xSemaphoreTake(s_mutex, pdMS_TO_TICKS(THERMAL_SNAPSHOT_WAIT_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  *out_snapshot = s_snapshot;
  int64_t age_ms = s_last_frame_us == 0
                       ? UINT32_MAX
                       : (esp_timer_get_time() - s_last_frame_us) / THERMAL_US_PER_MS;
  out_snapshot->frame_age_ms = age_ms > UINT32_MAX ? UINT32_MAX : (uint32_t)age_ms;
  out_snapshot->running = atomic_load(&s_is_running);
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

static void ensure_mutex(void) {
  portENTER_CRITICAL(&s_init_lock);
  if (s_mutex == NULL)
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_storage);
  portEXIT_CRITICAL(&s_init_lock);
}

static void state(thermal_state_t value, esp_err_t error, const char *detail) {
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_snapshot.state = value;
  s_snapshot.error = error;
  snprintf(s_snapshot.detail, sizeof(s_snapshot.detail), "%s", detail);
  xSemaphoreGive(s_mutex);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "%s: %s", detail, esp_err_to_name(error));
    led_signal_error();
  } else {
    ESP_LOGI(TAG, "%s", detail);
    if (value == THERMAL_STATE_LIVE)
      led_signal_info();
  }
}

static void frame_received(const thermal_parser_frame_t *frame, void *ctx) {
  (void)ctx;
  int64_t now = esp_timer_get_time();
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  bool is_first = !s_snapshot.has_frame;
  int32_t minimum = INT32_MAX;
  int32_t maximum = INT32_MIN;
  for (uint32_t i = 0; i < THERMAL_PIXELS; i++) {
    // Empirical centidegree decoding; signed range and accuracy are not qualified.
    int32_t value = (int16_t)frame->raw_pixels[i];
    s_snapshot.pixels_centi_c[i] = value;
    if (value < minimum) {
      minimum = value;
      s_snapshot.min_index = i;
    }
    if (value > maximum) {
      maximum = value;
      s_snapshot.max_index = i;
    }
  }
  s_snapshot.min_centi_c = minimum;
  s_snapshot.max_centi_c = maximum;
  s_snapshot.center_centi_c = s_snapshot.pixels_centi_c[THERMAL_CENTER_INDEX];
  s_snapshot.ambient_centi_c = (int16_t)frame->raw_ambient;
  s_snapshot.sequence++;
  s_snapshot.frames++;
  s_snapshot.has_frame = true;
  s_last_frame_us = now;
  if (s_rate_start_us == 0) {
    s_rate_start_us = now;
    s_rate_start_frames = s_snapshot.frames;
  } else if (now - s_rate_start_us >= THERMAL_FPS_WINDOW_US) {
    s_snapshot.fps_milli = (uint64_t)(s_snapshot.frames - s_rate_start_frames) * THERMAL_FPS_SCALE /
                           (now - s_rate_start_us);
    s_rate_start_us = now;
    s_rate_start_frames = s_snapshot.frames;
  }
  xSemaphoreGive(s_mutex);
  if (is_first)
    state(THERMAL_STATE_LIVE, ESP_OK, "Thermal image live");
}

static void invalidate_frame(void) {
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_snapshot.has_frame = false;
  s_snapshot.fps_milli = 0;
  s_rate_start_us = 0;
  xSemaphoreGive(s_mutex);
}

static esp_err_t enter_source(void) {
  int64_t deadline = esp_timer_get_time() + THERMAL_ROLE_SETTLE_US;
  esp_err_t err;
  do {
    if (atomic_load(&s_should_stop))
      return ESP_OK;
    err = husb320_set_host_mode(true);
    if (err != ESP_ERR_INVALID_STATE || husb320_host_mode())
      return err;
    vTaskDelay(pdMS_TO_TICKS(THERMAL_POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return err;
}

static esp_err_t route_host(void) {
  int64_t deadline = esp_timer_get_time() + THERMAL_ROUTE_SETTLE_US;
  esp_err_t err;
  do {
    if (atomic_load(&s_should_stop))
      return ESP_OK;
    err = usb_mux_set_host(true);
    if (err != ESP_ERR_INVALID_STATE)
      return err;
    vTaskDelay(pdMS_TO_TICKS(THERMAL_POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return err;
}

static void worker(void *arg) {
  (void)arg;
  bool has_awake = false, has_phy = false, has_role = false, has_host = false;
  bool has_route = false, is_powered = false, is_attached = false, was_connected = false;
  thermal_parser_t *parser = NULL;
  uint8_t *block = NULL;
  char power_detail[THERMAL_DETAIL_BYTES];
  const char *stage = "Power lease";
  esp_err_t err = power_manager_no_sleep_acquire();
  if (err != ESP_OK)
    goto cleanup;
  has_awake = true;
  stage = "USB is busy";
  has_phy = busb_host_claim();
  if (!has_phy) {
    err = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  parser = heap_caps_malloc(sizeof(*parser), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  block = heap_caps_malloc(USB_THERMAL_BLOCK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (parser == NULL || block == NULL) {
    ESP_LOGE(TAG, "Cannot allocate acquisition buffers");
    stage = "Camera buffers unavailable";
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  thermal_parser_init(parser, frame_received, NULL);
  state(THERMAL_STATE_UNPLUG, ESP_OK, "Unplug Mac; connect thermal camera");
  while (!atomic_load(&s_should_stop)) {
    battery_snapshot_t battery;
    if (battery_service_get(&battery) && battery.valid && !battery.vbus_present)
      break;
    vTaskDelay(pdMS_TO_TICKS(THERMAL_POLL_MS));
  }
  if (atomic_load(&s_should_stop))
    goto cleanup;
  state(THERMAL_STATE_SETUP, ESP_OK, "Preparing USB-C camera");
  stage = "USB-C source";
  err = enter_source();
  has_role = husb320_host_mode();
  if (err != ESP_OK || atomic_load(&s_should_stop))
    goto cleanup;
  stage = "USB driver";
  has_host = true;
  err = usb_thermal_start();
  if (err != ESP_OK)
    goto cleanup;
  stage = "USB data route";
  has_route = true;
  err = route_host();
  if (err != ESP_OK || atomic_load(&s_should_stop))
    goto cleanup;
  state(THERMAL_STATE_WAIT, ESP_OK, "Connect LSM164X camera");
  int64_t next_cc = 0, cc_deadline = 0, next_power = 0, enum_deadline = 0, frame_deadline = 0;
  uint32_t generation = 0;
  while (!atomic_load(&s_should_stop)) {
    int64_t now = esp_timer_get_time();
    stage = "USB route changed";
    if (!usb_mux_is_native()) {
      err = ESP_ERR_INVALID_STATE;
      break;
    }
    if (now >= next_cc) {
      next_cc = now + THERMAL_CC_POLL_US;
      stage = "USB-C attachment";
      bool attached = false;
      err = husb320_host_attached(&attached);
      if (err == ESP_ERR_TIMEOUT) {
        if (cc_deadline == 0) {
          cc_deadline = now + THERMAL_CC_RETRY_US;
          ESP_LOGW(TAG, "Retrying Type-C status");
          led_signal_warning();
        }
        if (now >= cc_deadline)
          break;
        err = ESP_OK;
      } else if (err != ESP_OK) {
        break;
      } else {
        cc_deadline = 0;
        is_attached = attached;
        if (!is_attached && is_powered) {
          stage = "Disable USB power";
          err = bq25896_host_power(false);
          if (err != ESP_OK)
            break;
          is_powered = false;
          enum_deadline = 0;
          frame_deadline = 0;
          invalidate_frame();
          thermal_parser_reset(parser);
          state(THERMAL_STATE_WAIT, ESP_OK, "Reconnect thermal camera");
        }
        if (is_attached && !is_powered) {
          stage = "5V boost";
          err = bq25896_host_power_with_limit(true, THERMAL_HOST_CURRENT_MA);
          if (err != ESP_OK) {
            battery_charge_snapshot_t power = {0};
            (void)battery_service_get_charge(&power);
            snprintf(power_detail,
                     sizeof(power_detail),
                     "5V: battery %u mV, fault %02X",
                     power.battery_voltage_mv,
                     power.charger.fault_live);
            stage = power_detail;
            break;
          }
          is_powered = true;
          enum_deadline = now + THERMAL_ENUM_TIMEOUT_US;
          next_power = now + THERMAL_POWER_POLL_US;
          state(THERMAL_STATE_WAIT, ESP_OK, "5V on; finding thermal camera");
        }
      }
    }
    if (is_powered && now >= next_power) {
      battery_charge_snapshot_t battery = {0};
      stage = "Camera power guard";
      if (!battery_service_get_charge(&battery) || !battery.valid || !battery.voltage_valid ||
          now - battery.sampled_at_us > THERMAL_BATTERY_MAX_AGE_US ||
          battery.battery_voltage_mv < THERMAL_MIN_BATTERY_MV || battery.charger.boost_fault ||
          battery.charger.thermal_regulation) {
        snprintf(power_detail,
                 sizeof(power_detail),
                 "Power: battery %u mV, fault %02X",
                 battery.battery_voltage_mv,
                 battery.charger.fault_live);
        stage = power_detail;
        err = ESP_ERR_INVALID_STATE;
        break;
      }
      next_power = now + THERMAL_POWER_POLL_US;
    }
    stage = "Camera USB stream";
    err = usb_thermal_poll();
    if (err != ESP_OK)
      break;
    usb_thermal_status_t status;
    usb_thermal_get_status(&status);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_snapshot.connected = status.is_connected;
    s_snapshot.bytes = status.bytes;
    s_snapshot.dropped = status.dropped;
    s_snapshot.usb_vid = status.vid;
    s_snapshot.usb_pid = status.pid;
    s_snapshot.bad_frames =
        parser->stats.bad_headers + parser->stats.bad_checksums + parser->stats.bad_footers;
    xSemaphoreGive(s_mutex);
    if (status.is_connected && !was_connected) {
      enum_deadline = 0;
      frame_deadline = now + THERMAL_FRAME_TIMEOUT_US;
      state(THERMAL_STATE_SETUP, ESP_OK, "Camera connected; waiting for image");
    } else if (!status.is_connected && was_connected) {
      frame_deadline = 0;
      enum_deadline = is_powered ? now + THERMAL_ENUM_TIMEOUT_US : 0;
      invalidate_frame();
      thermal_parser_reset(parser);
      state(THERMAL_STATE_WAIT, ESP_OK, "Reconnect thermal camera");
    }
    was_connected = status.is_connected;
    if (!status.is_connected && enum_deadline != 0 && now >= enum_deadline) {
      stage = "Camera USB enumeration timeout";
      err = ESP_ERR_TIMEOUT;
      break;
    }
    for (uint32_t i = 0; i < THERMAL_BLOCKS_PER_POLL; i++) {
      uint32_t current_generation;
      size_t length = usb_thermal_read(block, &current_generation);
      if (length == 0)
        break;
      if (current_generation != generation) {
        generation = current_generation;
        thermal_parser_reset(parser);
        invalidate_frame();
      }
      uint32_t frames_before = parser->stats.valid_frames;
      thermal_parser_feed(parser, block, length);
      if (parser->stats.valid_frames != frames_before)
        frame_deadline = now + THERMAL_FRAME_TIMEOUT_US;
    }
    if (status.is_connected && frame_deadline != 0 && now >= frame_deadline) {
      stage = "No valid thermal frames";
      err = ESP_ERR_TIMEOUT;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(THERMAL_POLL_MS));
  }
cleanup:
  invalidate_frame();
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_snapshot.connected = false;
  xSemaphoreGive(s_mutex);
  if (err != ESP_OK)
    state(THERMAL_STATE_ERROR, err, stage);
  else
    state(THERMAL_STATE_STOPPING, ESP_OK, "Releasing USB camera");
  if (has_role)
    cleanup_retry(power_off, "Waiting to disable USB power");
  if (has_host)
    cleanup_retry(usb_thermal_stop, "Waiting for USB callbacks to stop");
  if (has_route)
    cleanup_retry(restore_route, "Waiting to restore USB route");
  if (has_role)
    cleanup_retry(restore_role, "Waiting to restore Type-C role");
  if (has_phy)
    busb_host_release();
  free(block);
  free(parser);
  if (has_awake)
    power_manager_no_sleep_release();
  invalidate_frame();
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_snapshot.connected = false;
  xSemaphoreGive(s_mutex);
  usb_thermal_status_t final_usb;
  usb_thermal_get_status(&final_usb);
  if (final_usb.requires_restart)
    state(THERMAL_STATE_ERROR, ESP_ERR_NOT_FINISHED, "USB released; restart High Boy before retry");
  else if (err == ESP_OK)
    state(THERMAL_STATE_IDLE, ESP_OK, "Camera stopped");
  atomic_store(&s_is_running, false);
  vTaskDeleteWithCaps(NULL);
}

static void cleanup_retry(esp_err_t (*operation)(void), const char *detail) {
  int64_t deadline = esp_timer_get_time() + THERMAL_ENUM_TIMEOUT_US;
  bool has_reported = false;
  esp_err_t err;
  while ((err = operation()) != ESP_OK) {
    if (!has_reported && esp_timer_get_time() >= deadline) {
      state(THERMAL_STATE_ERROR, err, detail);
      has_reported = true;
    }
    vTaskDelay(pdMS_TO_TICKS(THERMAL_POLL_MS));
  }
}

static esp_err_t power_off(void) {
  return bq25896_host_power(false);
}

static esp_err_t restore_route(void) {
  return usb_mux_set_host(false);
}

static esp_err_t restore_role(void) {
  return husb320_set_host_mode(false);
}
