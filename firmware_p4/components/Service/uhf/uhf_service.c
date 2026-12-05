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

#include "uhf_service.h"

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
#include "nvs.h"

#include "battery_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "led_control.h"
#include "power_manager.h"
#include "sys_prio.h"
#include "tusb_desc.h"
#include "uhf_keyboard.h"
#include "uhf_protocol.h"
#include "usb_uhf.h"

#define UHF_WORKER_STACK_BYTES  8192U
#define UHF_POWER_ONLY_FLAG     0x10000U
#define UHF_BENCH_FLAG          0x20000U
#define UHF_POLL_MS             10U
#define UHF_SNAPSHOT_WAIT_MS    100U
#define UHF_NVS_NAMESPACE       "uhf"
#define UHF_NVS_HOST_KEY        "host_ma"
#define UHF_MIN_BATTERY_MV      3500U
#define UHF_ROLE_SETTLE_US      2000000LL
#define UHF_ROUTE_SETTLE_US     1000000LL
#define UHF_ENUM_TIMEOUT_US     15000000LL
#define UHF_BATTERY_MAX_AGE_US  5000000LL
#define UHF_POWER_POLL_US       1000000LL
#define UHF_POWER_SETTLE_US     350000LL
#define UHF_POWER_SETTLE_CC_US  50000LL
#define UHF_CC_POLL_US          100000LL
#define UHF_CC_RETRY_US         500000LL
#define UHF_US_PER_MS           1000LL
#define UHF_REPORTS_PER_POLL    128U
#define UHF_KEYBOARD_TIMEOUT_US 2000000LL
#define UHF_RESPONSE_TIMEOUT_US 2000000LL
#define UHF_INVENTORY_GAP_US    150000LL
#define UHF_MODEL_PREFIX        "NA7"
#define UHF_MODEL_PREFIX_BYTES  3U
#define UHF_END_STOPPED         1U

typedef struct {
  uint32_t parser_epoch;
  bool has_identity, is_initialized, inventory_pending, inventory_ack;
  bool stop_pending, stop_ack, was_paused;
  int64_t deadline, next_inventory_us;
  esp_err_t error;
} uhf_acquisition_t;

static const char *TAG = "UHF";
static portMUX_TYPE s_init_lock = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_mutex_storage;
static SemaphoreHandle_t s_mutex;
static EXT_RAM_BSS_ATTR uhf_snapshot_t s_snapshot;
static int64_t s_start_us, s_last_read_us;
static atomic_bool s_is_running, s_should_stop;
static atomic_uint s_parser_epoch;
static uhf_power_config_t s_power = {.selected_ma = UHF_HOST_DEFAULT_MA};
static bool s_is_power_loaded;
static int64_t s_bench_started_us;
static uhf_power_guard_t s_power_guard;

static void ensure_mutex(void);
static void load_power_locked(void);
static void state(uhf_state_t value, esp_err_t error, const char *detail);
static void tag_received(const char *text, void *ctx);
static void protocol_event(const uhf_protocol_event_t *event, void *ctx);
static esp_err_t acquisition_step(uhf_acquisition_t *acquisition, bool paused, int64_t now);
static esp_err_t send_stop(void);
static void worker(void *arg);
static esp_err_t enter_source(void);
static esp_err_t route_host(int64_t bench_deadline_us);
static void cleanup_retry(esp_err_t (*operation)(void), const char *detail);
static esp_err_t power_off(void);
static esp_err_t restore_route(void);
static esp_err_t restore_role(void);
static uint32_t elapsed_ms(int64_t start, int64_t now);
static bool bench_expired(int64_t deadline_us);
static void format_attachment_error(char *out_detail, size_t capacity);
static uhf_guard_reason_t
record_power_guard(const battery_charge_snapshot_t *battery, bool get_ok, int64_t checked_at_us);
static esp_err_t check_power_guard(char *detail, size_t capacity, int64_t checked_at_us);

esp_err_t uhf_service_start(void) {
  ensure_mutex();
  if (s_mutex == NULL) {
    ESP_LOGE(TAG, "Cannot create snapshot lock");
    return ESP_ERR_NO_MEM;
  }
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (atomic_load(&s_is_running)) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  load_power_locked();
  s_power.bench_session = s_power.bench_armed;
  s_power.session_power_only = s_power.bench_armed && s_power.bench_power_only;
  s_power.session_ma = s_power.bench_armed ? s_power.bench_current_ma : s_power.selected_ma;
  if (s_power.bench_armed)
    s_power.selected_ma = UHF_HOST_DEFAULT_MA;
  s_power.bench_armed = false;
  s_power.bench_current_ma = 0;
  s_power.bench_power_only = false;
  s_power.bench_elapsed_ms = 0;
  s_bench_started_us = 0;
  uint16_t session_ma = s_power.session_ma;
  uintptr_t worker_options = session_ma | (s_power.session_power_only ? UHF_POWER_ONLY_FLAG : 0U) |
                             (s_power.bench_session ? UHF_BENCH_FLAG : 0U);
  atomic_store(&s_is_running, true);
  atomic_store(&s_should_stop, false);
  atomic_store(&s_parser_epoch, 0);
  memset(&s_snapshot, 0, sizeof(s_snapshot));
  memset(&s_power_guard, 0, sizeof(s_power_guard));
  s_snapshot.last_read_age_ms = UINT32_MAX;
  s_start_us = esp_timer_get_time();
  s_last_read_us = 0;
  xSemaphoreGive(s_mutex);
  ESP_LOGI(TAG, "USB host session current limit: %u mA", session_ma);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "uhf",
                                      UHF_WORKER_STACK_BYTES,
                                      (void *)worker_options,
                                      SYS_PRIO_SERVICE_LO,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create UHF worker");
    state(UHF_STATE_ERROR, ESP_ERR_NO_MEM, "Cannot start reader worker");
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    atomic_store(&s_is_running, false);
    xSemaphoreGive(s_mutex);
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

void uhf_service_stop(void) {
  ensure_mutex();
  if (s_mutex == NULL)
    return;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_power.bench_armed = false;
  s_power.bench_current_ma = 0;
  s_power.bench_power_only = false;
  atomic_store(&s_should_stop, true);
  xSemaphoreGive(s_mutex);
}

bool uhf_service_running(void) {
  return atomic_load(&s_is_running);
}

esp_err_t uhf_service_get(uhf_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return ESP_ERR_INVALID_ARG;
  ensure_mutex();
  if (s_mutex == NULL || xSemaphoreTake(s_mutex, pdMS_TO_TICKS(UHF_SNAPSHOT_WAIT_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  *out_snapshot = s_snapshot;
  int64_t now = esp_timer_get_time();
  out_snapshot->elapsed_ms = elapsed_ms(s_start_us, now);
  out_snapshot->last_read_age_ms =
      s_last_read_us == 0 ? UINT32_MAX : elapsed_ms(s_last_read_us, now);
  out_snapshot->running = atomic_load(&s_is_running);
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t uhf_service_pause(bool paused) {
  if (!atomic_load(&s_is_running))
    return ESP_ERR_INVALID_STATE;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_snapshot.paused != paused) {
    s_snapshot.paused = paused;
    atomic_fetch_add(&s_parser_epoch, 1);
  }
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t uhf_service_clear(void) {
  ensure_mutex();
  if (s_mutex == NULL)
    return ESP_ERR_NO_MEM;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  memset(s_snapshot.tags, 0, sizeof(s_snapshot.tags));
  s_snapshot.total_reads = s_snapshot.stored_tags = s_snapshot.dropped_tags = 0;
  s_snapshot.sequence++;
  s_last_read_us = 0;
  atomic_fetch_add(&s_parser_epoch, 1);
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t uhf_service_power_get(uhf_power_config_t *out_config) {
  if (out_config == NULL)
    return ESP_ERR_INVALID_ARG;
  ensure_mutex();
  if (s_mutex == NULL)
    return ESP_ERR_NO_MEM;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  load_power_locked();
  *out_config = s_power;
  if (s_bench_started_us != 0)
    out_config->bench_elapsed_ms = elapsed_ms(s_bench_started_us, esp_timer_get_time());
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t uhf_service_power_set(uint16_t current_ma, bool save) {
  if (current_ma != UHF_HOST_DEFAULT_MA && current_ma != UHF_HOST_TRIAL_MA &&
      current_ma != UHF_HOST_A7_MA)
    return ESP_ERR_INVALID_ARG;
  ensure_mutex();
  if (s_mutex == NULL)
    return ESP_ERR_NO_MEM;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (atomic_load(&s_is_running)) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  load_power_locked();
  esp_err_t err = ESP_OK;
  if (save) {
    nvs_handle_t handle;
    err = nvs_open(UHF_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
      err = nvs_set_u16(handle, UHF_NVS_HOST_KEY, current_ma);
      if (err == ESP_OK)
        err = nvs_commit(handle);
      nvs_close(handle);
    }
  }
  if (err == ESP_OK) {
    s_power.selected_ma = current_ma;
    s_power.bench_armed = false;
    s_power.bench_current_ma = 0;
    s_power.bench_power_only = false;
    if (save) {
      s_power.persisted_ma = current_ma;
      s_power.has_persisted = true;
    }
  }
  xSemaphoreGive(s_mutex);
  return err;
}

static esp_err_t select_bench(uint16_t current_ma, bool power_only) {
  ensure_mutex();
  if (s_mutex == NULL)
    return ESP_ERR_NO_MEM;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (atomic_load(&s_is_running)) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  load_power_locked();
  s_power.bench_armed = current_ma != 0;
  s_power.bench_current_ma = current_ma;
  s_power.bench_power_only = current_ma != 0 && power_only;
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t uhf_service_bench_arm(bool arm) {
  return select_bench(arm ? UHF_HOST_BENCH_MA : 0, false);
}

esp_err_t uhf_service_bench_arm_current(uint16_t current_ma) {
  if (current_ma != UHF_HOST_BENCH_MA && current_ma != UHF_HOST_PROBE_BENCH_MA)
    return ESP_ERR_INVALID_ARG;
  return select_bench(current_ma, false);
}

esp_err_t uhf_service_power_only_arm(bool arm) {
  return select_bench(arm ? UHF_HOST_PROBE_BENCH_MA : 0, arm);
}

esp_err_t uhf_service_guard_get(uhf_power_guard_t *out_guard) {
  if (out_guard == NULL)
    return ESP_ERR_INVALID_ARG;
  ensure_mutex();
  if (s_mutex == NULL)
    return ESP_ERR_NO_MEM;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  *out_guard = s_power_guard;
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

const char *uhf_service_guard_reason_name(uhf_guard_reason_t reason) {
  switch (reason) {
    case UHF_GUARD_NONE:
      return "not checked";
    case UHF_GUARD_OK:
      return "ok";
    case UHF_GUARD_SNAPSHOT:
      return "snapshot invalid";
    case UHF_GUARD_VOLTAGE:
      return "voltage invalid";
    case UHF_GUARD_STALE:
      return "snapshot stale";
    case UHF_GUARD_LOW_BATTERY:
      return "battery low";
    case UHF_GUARD_BOOST:
      return "boost fault";
    case UHF_GUARD_THERMAL:
      return "thermal";
    default:
      return "unknown";
  }
}

static uhf_guard_reason_t
record_power_guard(const battery_charge_snapshot_t *battery, bool get_ok, int64_t checked_at_us) {
  const bq25896_telem_t *charger = &battery->charger;
  uhf_power_guard_t guard = {
      .checked_at_us = checked_at_us,
      .sampled_at_us = battery->sampled_at_us,
      .age_us = checked_at_us - battery->sampled_at_us,
      .get_ok = get_ok,
      .valid = battery->valid,
      .voltage_valid = battery->voltage_valid,
      .voltage_from_gauge = battery->voltage_from_gauge,
      .gauge_valid = battery->gauge_valid,
      .adc_valid = charger->adc_valid,
      .boost_fault = charger->boost_fault,
      .thermal_regulation = charger->thermal_regulation,
      .vbus_good = charger->vbus_good,
      .power_good = charger->power_good,
      .charge_enabled = charger->charge_enabled,
      .otg_enabled = charger->otg_enabled,
      .hiz_enabled = charger->hiz_enabled,
      .recovery_required = charger->is_recovery_required,
      .current_valid = battery->current_valid,
      .battery_mv = battery->battery_voltage_mv,
      .charger_mv = charger->vbat_mv,
      .vbus_mv = charger->vbus_mv,
      .boost_limit_ma = charger->boost_current_limit_ma,
      .current_ma = battery->battery_current_ma,
      .raw_status = charger->raw_status,
      .fault_latched = charger->fault_latched,
      .fault_live = charger->fault_live,
      .fault = charger->fault,
      .vbus = charger->vbus,
      .ntc_state = charger->ntc_state,
      .raw_adc_control = charger->raw_adc_control,
      .raw_power_control = charger->raw_power_control,
      .raw_boost_control = charger->raw_boost_control,
  };
  // Preserve every original rejection criterion; only retain and label its cause.
  if (!get_ok || !battery->valid)
    guard.reason = battery->sampled_at_us != 0 && guard.age_us > UHF_BATTERY_MAX_AGE_US
                       ? UHF_GUARD_STALE
                       : UHF_GUARD_SNAPSHOT;
  else if (!battery->voltage_valid)
    guard.reason = UHF_GUARD_VOLTAGE;
  else if (guard.age_us > UHF_BATTERY_MAX_AGE_US)
    guard.reason = UHF_GUARD_STALE;
  else if (battery->battery_voltage_mv < UHF_MIN_BATTERY_MV)
    guard.reason = UHF_GUARD_LOW_BATTERY;
  else if (charger->boost_fault)
    guard.reason = UHF_GUARD_BOOST;
  else if (charger->thermal_regulation)
    guard.reason = UHF_GUARD_THERMAL;
  else
    guard.reason = UHF_GUARD_OK;
  snprintf(
      guard.status, sizeof(guard.status), "%s", battery->status != NULL ? battery->status : "");
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  guard.sequence = s_power_guard.sequence + 1;
  s_power_guard = guard;
  xSemaphoreGive(s_mutex);
  return guard.reason;
}

static esp_err_t check_power_guard(char *detail, size_t capacity, int64_t checked_at_us) {
  battery_charge_snapshot_t battery = {0};
  bool get_ok = battery_service_get_charge(&battery);
  uhf_guard_reason_t reason = record_power_guard(&battery, get_ok, checked_at_us);
  if (reason == UHF_GUARD_OK)
    return ESP_OK;
  snprintf(detail,
           capacity,
           "Power %s %umV f%02X/%02X th%u",
           uhf_service_guard_reason_name(reason),
           battery.battery_voltage_mv,
           battery.charger.fault_latched,
           battery.charger.fault_live,
           battery.charger.thermal_regulation);
  return ESP_ERR_INVALID_STATE;
}

static void load_power_locked(void) {
  if (s_is_power_loaded)
    return;
  s_is_power_loaded = true;
  nvs_handle_t handle;
  uint16_t current_ma = UHF_HOST_DEFAULT_MA;
  esp_err_t err = nvs_open(UHF_NVS_NAMESPACE, NVS_READONLY, &handle);
  if (err == ESP_OK) {
    err = nvs_get_u16(handle, UHF_NVS_HOST_KEY, &current_ma);
    nvs_close(handle);
  }
  if (err == ESP_OK && (current_ma == UHF_HOST_DEFAULT_MA || current_ma == UHF_HOST_TRIAL_MA ||
                        current_ma == UHF_HOST_A7_MA)) {
    s_power.selected_ma = s_power.persisted_ma = current_ma;
    s_power.has_persisted = true;
  } else if (err != ESP_ERR_NVS_NOT_FOUND) {
    ESP_LOGW(TAG,
             "Ignoring saved USB current %u mA (%s); using %u mA",
             current_ma,
             esp_err_to_name(err),
             UHF_HOST_DEFAULT_MA);
  }
}

static void ensure_mutex(void) {
  portENTER_CRITICAL(&s_init_lock);
  if (s_mutex == NULL)
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_storage);
  portEXIT_CRITICAL(&s_init_lock);
}

static uint32_t elapsed_ms(int64_t start, int64_t now) {
  int64_t value = now > start ? (now - start) / UHF_US_PER_MS : 0;
  return value > UINT32_MAX ? UINT32_MAX : (uint32_t)value;
}

static bool bench_expired(int64_t deadline_us) {
  return deadline_us != 0 && esp_timer_get_time() >= deadline_us;
}

static void format_attachment_error(char *out_detail, size_t capacity) {
  husb320_host_diagnostic_t diagnostic = {0};
  (void)husb320_host_diagnostic_get(&diagnostic);
  const husb320_host_sample_t *sample = &diagnostic.last;
  snprintf(out_detail,
           capacity,
           "CC %s r%02X s%02X/%02X t%02X v%X @%02X",
           husb320_host_reason_name(sample->reason),
           sample->role,
           sample->status,
           sample->check,
           sample->type,
           sample->valid,
           sample->last_reg);
}

static void state(uhf_state_t value, esp_err_t error, const char *detail) {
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
    if (value == UHF_STATE_LIVE)
      led_signal_info();
  }
}

static void tag_received(const char *text, void *ctx) {
  int64_t now = esp_timer_get_time();
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_snapshot.paused ||
      (ctx != NULL && *(const uint32_t *)ctx != atomic_load(&s_parser_epoch))) {
    xSemaphoreGive(s_mutex);
    return;
  }
  uint32_t index = 0;
  while (index < s_snapshot.stored_tags && strcmp(s_snapshot.tags[index].text, text) != 0)
    index++;
  if (s_snapshot.total_reads != UINT32_MAX)
    s_snapshot.total_reads++;
  s_snapshot.sequence++;
  s_last_read_us = now;
  if (index == UHF_MAX_TAGS) {
    if (s_snapshot.dropped_tags != UINT32_MAX)
      s_snapshot.dropped_tags++;
    xSemaphoreGive(s_mutex);
    return;
  }
  uhf_tag_t *tag = &s_snapshot.tags[index];
  uint32_t stamp = elapsed_ms(s_start_us, now);
  if (index == s_snapshot.stored_tags) {
    snprintf(tag->text, sizeof(tag->text), "%s", text);
    tag->first_seen_ms = stamp;
    s_snapshot.stored_tags++;
  }
  if (tag->reads != UINT32_MAX)
    tag->reads++;
  tag->last_seen_ms = stamp;
  xSemaphoreGive(s_mutex);
}

static void protocol_event(const uhf_protocol_event_t *event, void *ctx) {
  uhf_acquisition_t *acquisition = ctx;
  switch (event->type) {
    case UHF_PROTOCOL_EVENT_READER_INFO:
      if (strncmp(event->serial, UHF_MODEL_PREFIX, UHF_MODEL_PREFIX_BYTES) != 0) {
        acquisition->error = ESP_ERR_NOT_SUPPORTED;
        break;
      }
      acquisition->has_identity = true;
      xSemaphoreTake(s_mutex, portMAX_DELAY);
      s_snapshot.vendor_ready = true;
      xSemaphoreGive(s_mutex);
      break;
    case UHF_PROTOCOL_EVENT_INVENTORY_ACK:
      if (event->status != 0)
        acquisition->error = ESP_FAIL;
      else
        acquisition->inventory_ack = true;
      break;
    case UHF_PROTOCOL_EVENT_STOP_ACK:
      if (event->status != 0)
        acquisition->error = ESP_FAIL;
      else
        acquisition->stop_ack = true;
      break;
    case UHF_PROTOCOL_EVENT_END:
      if (event->status > UHF_END_STOPPED)
        acquisition->error = ESP_FAIL;
      acquisition->inventory_pending = false;
      acquisition->next_inventory_us = esp_timer_get_time() + UHF_INVENTORY_GAP_US;
      break;
    case UHF_PROTOCOL_EVENT_TAG:
      if (acquisition->has_identity && acquisition->inventory_pending &&
          acquisition->inventory_ack && !acquisition->stop_pending)
        tag_received(event->epc, &acquisition->parser_epoch);
      break;
    default:
      break;
  }
}

static esp_err_t send_stop(void) {
  uint8_t command[UHF_PROTOCOL_REPORT_BYTES];
  esp_err_t err = uhf_protocol_encode_stop(command);
  return err == ESP_OK ? usb_uhf_command(command, sizeof(command)) : err;
}

static esp_err_t acquisition_step(uhf_acquisition_t *acquisition, bool paused, int64_t now) {
  if (acquisition->error != ESP_OK)
    return acquisition->error;
  if (!acquisition->has_identity)
    return now >= acquisition->deadline ? ESP_ERR_TIMEOUT : ESP_OK;
  if (!acquisition->is_initialized || (paused && !acquisition->was_paused)) {
    acquisition->inventory_pending = false;
    acquisition->stop_pending = true;
    acquisition->stop_ack = false;
    acquisition->deadline = now + UHF_RESPONSE_TIMEOUT_US;
    acquisition->is_initialized = true;
    acquisition->was_paused = paused;
    return send_stop();
  }
  acquisition->was_paused = paused;
  if (acquisition->stop_pending) {
    if (acquisition->stop_ack) {
      acquisition->stop_pending = false;
      acquisition->next_inventory_us = now + UHF_INVENTORY_GAP_US;
    } else {
      return now >= acquisition->deadline ? ESP_ERR_TIMEOUT : ESP_OK;
    }
  }
  if (acquisition->inventory_pending)
    return now >= acquisition->deadline ? ESP_ERR_TIMEOUT : ESP_OK;
  if (paused || now < acquisition->next_inventory_us)
    return ESP_OK;
  uint8_t command[UHF_PROTOCOL_REPORT_BYTES];
  esp_err_t err = uhf_protocol_encode_inventory(command, false);
  if (err != ESP_OK)
    return err;
  acquisition->inventory_pending = true;
  acquisition->inventory_ack = false;
  acquisition->deadline = now + UHF_RESPONSE_TIMEOUT_US;
  return usb_uhf_command(command, sizeof(command));
}

static esp_err_t enter_source(void) {
  int64_t deadline = esp_timer_get_time() + UHF_ROLE_SETTLE_US;
  esp_err_t err;
  do {
    if (atomic_load(&s_should_stop))
      return ESP_OK;
    err = husb320_set_host_mode(true);
    if (err != ESP_ERR_INVALID_STATE || husb320_host_mode())
      return err;
    vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return err;
}

static esp_err_t route_host(int64_t bench_deadline_us) {
  int64_t deadline = esp_timer_get_time() + UHF_ROUTE_SETTLE_US;
  esp_err_t err;
  do {
    if (atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
      return ESP_OK;
    err = usb_mux_set_host(true);
    if (err != ESP_ERR_INVALID_STATE)
      return err;
    vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
  } while (esp_timer_get_time() < deadline);
  return err;
}

static void worker(void *arg) {
  const uint16_t session_ma = (uint16_t)(uintptr_t)arg;
  const bool is_power_only = ((uintptr_t)arg & UHF_POWER_ONLY_FLAG) != 0;
  const bool is_bench = ((uintptr_t)arg & UHF_BENCH_FLAG) != 0;
  int64_t bench_started_us = 0, bench_deadline_us = 0;
  uint32_t bench_elapsed_ms = 0;
  bool has_awake = false, has_phy = false, has_role = false, has_host = false;
  bool has_route = false, is_powered = false, is_attached = false, was_connected = false;
  bool power_ready = false;
  uhf_acquisition_t acquisition = {0};
  uhf_protocol_t *protocol = NULL;
  uhf_keyboard_t *parser = NULL;
  usb_uhf_report_t *report = NULL;
  char power_detail[UHF_DETAIL_BYTES];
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
  if (!is_power_only) {
    protocol = heap_caps_malloc(sizeof(*protocol), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    parser = heap_caps_malloc(sizeof(*parser), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    report = heap_caps_malloc(sizeof(*report), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (protocol == NULL || parser == NULL || report == NULL) {
      ESP_LOGE(TAG, "Cannot allocate acquisition buffers");
      stage = "Reader buffers unavailable";
      err = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    uhf_keyboard_init(parser, tag_received, &acquisition.parser_epoch);
    err = uhf_protocol_init(protocol, protocol_event, &acquisition);
    if (err != ESP_OK)
      goto cleanup;
  }
  state(UHF_STATE_UNPLUG, ESP_OK, "Unplug Mac; connect UHF reader");
  while (!atomic_load(&s_should_stop)) {
    battery_snapshot_t battery;
    if (battery_service_get(&battery) && battery.valid && !battery.vbus_present)
      break;
    vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
  }
  if (atomic_load(&s_should_stop))
    goto cleanup;
  state(UHF_STATE_SETUP,
        ESP_OK,
        is_power_only ? "Preparing power-only test" : "Preparing USB-C reader");
  stage = "USB-C source";
  err = enter_source();
  has_role = husb320_host_mode();
  if (err != ESP_OK || atomic_load(&s_should_stop))
    goto cleanup;
  state(UHF_STATE_WAIT, ESP_OK, "Connect A7 reader");
  int64_t next_cc = 0, cc_deadline = 0, next_power = 0, enum_deadline = 0;
  int64_t power_settle_until = 0;
  uint32_t generation = 0;
  int64_t last_keyboard_us = 0;
  while (!atomic_load(&s_should_stop)) {
    int64_t now = esp_timer_get_time();
    if (bench_expired(bench_deadline_us))
      break;
    stage = "USB route changed";
    if (has_route && !usb_mux_is_native()) {
      err = ESP_ERR_INVALID_STATE;
      break;
    }
    if (now >= next_cc || (is_powered && !power_ready && now >= power_settle_until)) {
      next_cc = now + (is_powered && !power_ready ? UHF_POWER_SETTLE_CC_US : UHF_CC_POLL_US);
      stage = "USB-C attachment";
      bool attached = false;
      err = husb320_host_attached(&attached);
      if (err == ESP_ERR_TIMEOUT) {
        if (cc_deadline == 0) {
          cc_deadline = now + UHF_CC_RETRY_US;
          ESP_LOGW(TAG, "Retrying Type-C status");
          led_signal_warning();
        }
        if (now >= cc_deadline) {
          format_attachment_error(power_detail, sizeof(power_detail));
          stage = power_detail;
          break;
        }
        err = ESP_OK;
      } else if (err != ESP_OK) {
        format_attachment_error(power_detail, sizeof(power_detail));
        stage = power_detail;
        break;
      } else {
        cc_deadline = 0;
        is_attached = attached;
        if (!is_attached && is_powered) {
          if (is_bench)
            break;
          goto disconnected;
        }
        if (is_attached && !is_powered) {
          if (atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
            break;
          stage = "5V boost";
          if (is_bench && bench_started_us == 0) {
            bench_started_us = esp_timer_get_time();
            bench_deadline_us = bench_started_us + (int64_t)UHF_BENCH_DURATION_MS * UHF_US_PER_MS;
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_bench_started_us = bench_started_us;
            xSemaphoreGive(s_mutex);
          }
          err = bq25896_host_power_with_limit(true, session_ma);
          if (err != ESP_OK) {
            bq25896_host_diagnostic_t power = {0};
            (void)bq25896_host_diagnostic_get(&power);
            snprintf(power_detail,
                     sizeof(power_detail),
                     "5V %s: %umV a%u v%u s%02X f%02X",
                     bq25896_host_stage_name(power.stage),
                     power.battery_mv,
                     power.voltage_valid,
                     power.vbus_good,
                     power.status,
                     power.has_startup_fault ? power.startup_fault : power.fault_live);
            stage = power_detail;
            break;
          }
          is_powered = true;
          now = esp_timer_get_time();
          power_settle_until = now + UHF_POWER_SETTLE_US;
          next_cc = now + UHF_POWER_SETTLE_CC_US;
          next_power = now + UHF_POWER_POLL_US;
          state(UHF_STATE_SETUP,
                ESP_OK,
                is_power_only ? "5V ON; power-only test" : "5V on; stabilizing reader for 350 ms");
        }
      }
    }
    now = esp_timer_get_time();
    if (bench_expired(bench_deadline_us))
      break;
    if (is_powered && now >= next_power) {
      stage = power_detail;
      err = check_power_guard(power_detail, sizeof(power_detail), now);
      if (err != ESP_OK)
        break;
      next_power = now + UHF_POWER_POLL_US;
    }
    if (atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
      break;
    if (is_power_only) {
      if (is_powered && now >= power_settle_until)
        power_ready = true;
      vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
      continue;
    }
    if (!has_host) {
      if (!is_powered || now < power_settle_until || cc_deadline != 0) {
        vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
        continue;
      }
      power_ready = true;
      stage = "USB data route";
      has_route = true;
      err = route_host(bench_deadline_us);
      if (err != ESP_OK || atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
        break;
      // Revalidate physical attachment after a potentially contended route change.
      stage = "USB-C attachment before host";
      bool attached = false;
      err = husb320_host_attached(&attached);
      if (err != ESP_OK) {
        format_attachment_error(power_detail, sizeof(power_detail));
        stage = power_detail;
        break;
      }
      if (!attached) {
        if (is_bench)
          break;
        goto disconnected;
      }
      now = esp_timer_get_time();
      if (now >= next_power) {
        stage = power_detail;
        err = check_power_guard(power_detail, sizeof(power_detail), now);
        if (err != ESP_OK)
          break;
        next_power = now + UHF_POWER_POLL_US;
      }
      if (atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
        break;
      stage = "USB driver";
      has_host = true;
      err = usb_uhf_start();
      if (err != ESP_OK || atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
        break;
      stage = "USB-C attachment after host";
      err = husb320_host_attached(&attached);
      if (err != ESP_OK) {
        format_attachment_error(power_detail, sizeof(power_detail));
        stage = power_detail;
        break;
      }
      if (!attached) {
        if (is_bench)
          break;
        goto disconnected;
      }
      now = esp_timer_get_time();
      if (now >= next_power) {
        stage = power_detail;
        err = check_power_guard(power_detail, sizeof(power_detail), now);
        if (err != ESP_OK)
          break;
        next_power = now + UHF_POWER_POLL_US;
      }
      if (atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
        break;
      enum_deadline = now + UHF_ENUM_TIMEOUT_US;
      state(UHF_STATE_WAIT, ESP_OK, "5V stable; finding UHF reader");
    }
    stage = "Reader USB stream";
    err = usb_uhf_poll();
    if (err != ESP_OK)
      break;
    if (bench_expired(bench_deadline_us))
      break;
    usb_uhf_status_t status;
    usb_uhf_get_status(&status);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_snapshot.connected = status.is_connected;
    s_snapshot.report_count = status.reports;
    s_snapshot.usb_vid = status.vid;
    s_snapshot.usb_pid = status.pid;
    s_snapshot.malformed_reports = parser->malformed + status.dropped + protocol->malformed +
                                   protocol->crc_errors + protocol->unsupported;
    bool paused = s_snapshot.paused;
    uint32_t current_epoch = atomic_load(&s_parser_epoch);
    xSemaphoreGive(s_mutex);
    if (current_epoch != acquisition.parser_epoch) {
      acquisition.parser_epoch = current_epoch;
      uhf_keyboard_reset(parser, true);
    }
    if (status.is_connected && !was_connected) {
      enum_deadline = 0;
      generation = status.generation;
      uhf_protocol_reset(protocol);
      memset(&acquisition, 0, sizeof(acquisition));
      acquisition.parser_epoch = current_epoch;
      acquisition.deadline = now + UHF_RESPONSE_TIMEOUT_US;
      uint8_t command[UHF_PROTOCOL_REPORT_BYTES];
      err = uhf_protocol_encode_reader_info(command);
      if (err == ESP_OK)
        err = usb_uhf_command(command, sizeof(command));
      if (err != ESP_OK) {
        stage = "Reader identification request";
        break;
      }
      state(UHF_STATE_SETUP, ESP_OK, "Verifying A7 reader identity");
    } else if (!status.is_connected && was_connected) {
      enum_deadline = is_powered ? now + UHF_ENUM_TIMEOUT_US : 0;
      uhf_keyboard_reset(parser, true);
      uhf_protocol_reset(protocol);
      acquisition.has_identity = false;
      xSemaphoreTake(s_mutex, portMAX_DELAY);
      s_snapshot.vendor_ready = false;
      xSemaphoreGive(s_mutex);
      state(UHF_STATE_WAIT, ESP_OK, "Reconnect UHF reader");
    }
    was_connected = status.is_connected;
    if (!status.is_connected && enum_deadline != 0 && now >= enum_deadline) {
      stage = "Reader USB enumeration timeout";
      err = ESP_ERR_TIMEOUT;
      break;
    }
    for (uint32_t i = 0; i < UHF_REPORTS_PER_POLL && usb_uhf_read(report); i++) {
      if (report->generation != generation) {
        generation = report->generation;
        uhf_keyboard_reset(parser, true);
        uhf_protocol_reset(protocol);
      }
      if (report->kind == USB_UHF_REPORT_VENDOR) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_snapshot.vendor_report_count++;
        s_snapshot.last_vendor_len = report->length;
        memcpy(s_snapshot.last_vendor, report->bytes, report->length);
        xSemaphoreGive(s_mutex);
        bool had_identity = acquisition.has_identity;
        err = uhf_protocol_feed(protocol, report->bytes, report->length);
        if (err != ESP_OK)
          break;
        if (!had_identity && acquisition.has_identity)
          state(UHF_STATE_LIVE, ESP_OK, "A7 verified; reading EPC tags");
      } else if (!paused && !acquisition.has_identity) {
        if (parser->used != 0 && last_keyboard_us != 0 &&
            now - last_keyboard_us >= UHF_KEYBOARD_TIMEOUT_US) {
          parser->malformed++;
          uhf_keyboard_reset(parser, true);
        }
        last_keyboard_us = now;
        uhf_keyboard_feed(parser, report->bytes, report->length);
      }
    }
    if (err != ESP_OK)
      break;
    if (atomic_load(&s_should_stop) || bench_expired(bench_deadline_us))
      break;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    paused = s_snapshot.paused;
    xSemaphoreGive(s_mutex);
    if (is_powered && status.is_connected) {
      stage = acquisition.has_identity ? "Reader inventory response" : "A7 identity verification";
      err = acquisition_step(&acquisition, paused, now);
      if (err != ESP_OK)
        break;
    }
    vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
    continue;
disconnected:
    // A physical reconnect repeats power -> settle -> mux -> host acquisition.
    stage = "Disable USB power";
    err = bq25896_host_power(false);
    if (err != ESP_OK)
      break;
    is_powered = power_ready = is_attached = false;
    enum_deadline = 0;
    if (has_host) {
      cleanup_retry(usb_uhf_stop, "Waiting for USB disconnect cleanup");
      has_host = false;
    }
    if (has_route) {
      cleanup_retry(restore_route, "Waiting to restore disconnected USB route");
      has_route = false;
    }
    was_connected = false;
    uhf_keyboard_reset(parser, true);
    uhf_protocol_reset(protocol);
    memset(&acquisition, 0, sizeof(acquisition));
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_snapshot.connected = false;
    s_snapshot.vendor_ready = false;
    xSemaphoreGive(s_mutex);
    next_cc = 0;
    state(UHF_STATE_WAIT, ESP_OK, "Reconnect UHF reader");
    vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
  }
cleanup:
  // The bench window ends with power removal, without waiting for a USB Stop reply.
  if (is_bench && has_role)
    cleanup_retry(power_off, "Waiting to disable USB power");
  if (is_bench) {
    bench_elapsed_ms =
        bench_started_us == 0 ? 0 : elapsed_ms(bench_started_us, esp_timer_get_time());
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_power.bench_elapsed_ms = bench_elapsed_ms;
    s_bench_started_us = 0;
    xSemaphoreGive(s_mutex);
  }
  if (!is_bench && has_host && acquisition.has_identity) {
    esp_err_t stop_err = send_stop();
    if (stop_err != ESP_OK) {
      ESP_LOGW(TAG, "Reader stop failed; removing USB power: %s", esp_err_to_name(stop_err));
      led_signal_warning();
    }
  }
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_snapshot.connected = false;
  s_snapshot.vendor_ready = false;
  xSemaphoreGive(s_mutex);
  if (err != ESP_OK)
    state(UHF_STATE_ERROR, err, stage);
  else
    state(UHF_STATE_STOPPING, ESP_OK, "Releasing USB reader");
  if (!is_bench && has_role)
    cleanup_retry(power_off, "Waiting to disable USB power");
  if (has_host)
    cleanup_retry(usb_uhf_stop, "Waiting for USB callbacks to stop");
  if (has_route)
    cleanup_retry(restore_route, "Waiting to restore USB route");
  if (has_role)
    cleanup_retry(restore_role, "Waiting to restore Type-C role");
  if (has_phy)
    busb_host_release();
  free(report);
  free(parser);
  free(protocol);
  if (has_awake)
    power_manager_no_sleep_release();
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_snapshot.connected = false;
  s_snapshot.vendor_ready = false;
  xSemaphoreGive(s_mutex);
  if (err == ESP_OK) {
    if (is_bench) {
      snprintf(power_detail,
               sizeof(power_detail),
               "%umA %stest stopped: %lu ms",
               session_ma,
               is_power_only ? "power-only " : "",
               (unsigned long)bench_elapsed_ms);
      state(UHF_STATE_IDLE, ESP_OK, power_detail);
    } else {
      state(UHF_STATE_IDLE, ESP_OK, "Reader stopped");
    }
  }
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  atomic_store(&s_is_running, false);
  xSemaphoreGive(s_mutex);
  vTaskDeleteWithCaps(NULL);
}

static void cleanup_retry(esp_err_t (*operation)(void), const char *detail) {
  int64_t deadline = esp_timer_get_time() + UHF_ENUM_TIMEOUT_US;
  bool has_reported = false;
  esp_err_t err;
  while ((err = operation()) != ESP_OK) {
    if (!has_reported && esp_timer_get_time() >= deadline) {
      state(UHF_STATE_ERROR, err, detail);
      has_reported = true;
    }
    vTaskDelay(pdMS_TO_TICKS(UHF_POLL_MS));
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
