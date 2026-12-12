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

#include "spi_session.h"

#include <string.h>

#include "esp_log.h"
#include "led_control.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "resource_mgr.h"
#include "spi_bridge.h"
#include "spi_timeouts.h"

static const char *TAG = "SPI_SESSION";

#define AP_MONITOR_PARAMS_SIZE    5
#define AP_MONITOR_CHANNEL_INDEX  1
#define AP_MONITOR_MODE_INDEX     2
#define AP_MONITOR_BAND_INDEX     3
#define AP_MONITOR_PRESERVE_INDEX 4

#define HEARTBEAT_INTERVAL_MS 2000
#define HEARTBEAT_FAIL_LIMIT  3
#define HEARTBEAT_TIMEOUT_MS  1000
#define HEARTBEAT_STACK_SIZE  3072
#define ACK_INTERVAL_MIN_MS   50
#define SEQUENCE_HALF_RANGE   UINT32_C(0x80000000)

typedef struct {
  uint32_t session_id;
  spi_id_t op_id;
  uint32_t last_received_seq;
  uint32_t ack_interval_ms;
  spi_session_stream_cb_t on_stream;
  spi_session_lost_cb_t on_lost;
  TaskHandle_t heartbeat_task;
  bool stop_requested;
  bool stop_in_flight;
} session_state_t;

static session_state_t s_state = {0};
static SemaphoreHandle_t s_mutex = NULL;
static bool s_initialized = false;
// Preserve the source of a callback after releasing s_mutex. A stop/start may
// otherwise replace s_state before the consumer handles this old record.
static __thread uint32_t s_callback_session_id = SPI_SESSION_INVALID_ID;

uint32_t spi_session_callback_id(void) {
  return s_callback_session_id;
}

// The RES_WIFI grant held for the active session (UI/firmware path). Released
// whenever the session ends; see notify_lost_locked and spi_session_stop.
static res_handle_t s_res_handle = RES_HANDLE_NONE;

static void notify_lost_locked(const char *reason) {
  if (s_state.session_id == SPI_SESSION_INVALID_ID)
    return;

  ESP_LOGW(TAG,
           "Session 0x%08lx (op 0x%04X) lost: %s",
           (unsigned long)s_state.session_id,
           s_state.op_id,
           reason);
  led_signal_warning();

  uint32_t lost_id = s_state.session_id;
  spi_id_t lost_op = s_state.op_id;
  spi_session_lost_cb_t cb = s_state.on_lost;
  spi_id_t stream_id = s_state.op_id;

  spi_bridge_unregister_stream_cb(stream_id);
  memset(&s_state, 0, sizeof(s_state));
  resource_release(s_res_handle); // safe under the lock: never fires a callback
  s_res_handle = RES_HANDLE_NONE;

  if (cb != NULL)
    cb(lost_id, lost_op);
}

void spi_session_link_lost(void) {
  if (s_mutex == NULL)
    return;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  notify_lost_locked("physical link recovery");
  xSemaphoreGive(s_mutex);
}

// resource_mgr fires this (outside its lock) if a higher-priority owner takes the
// radio from us. The grant is already released; drop the session too.
static void session_res_revoked(void *user) {
  (void)user;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  s_res_handle = RES_HANDLE_NONE;
  notify_lost_locked("radio preempted");
  xSemaphoreGive(s_mutex);
}

static void on_session_stream(spi_id_t id, const uint8_t *payload, uint8_t len) {
  (void)id;
  if (len < sizeof(spi_stream_meta_t))
    return;

  spi_stream_meta_t meta;
  memcpy(&meta, payload, sizeof(meta));

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_state.session_id == SPI_SESSION_INVALID_ID || meta.session_id != s_state.session_id ||
      s_state.stop_requested) {
    xSemaphoreGive(s_mutex);
    return; // stale or alien stream — drop silently
  }
  if (s_state.ack_interval_ms != 0 && meta.seq <= s_state.last_received_seq) {
    uint32_t advance = meta.seq - s_state.last_received_seq;
    if (meta.seq < s_state.last_received_seq && advance < SEQUENCE_HALF_RANGE)
      notify_lost_locked("stream sequence wrapped; restart required");
    xSemaphoreGive(s_mutex);
    return;
  }
  if (meta.seq > s_state.last_received_seq) {
    s_state.last_received_seq = meta.seq;
  }
  spi_session_stream_cb_t cb = s_state.on_stream;
  xSemaphoreGive(s_mutex);

  if (cb != NULL) {
    uint32_t previous_callback_id = s_callback_session_id;
    s_callback_session_id = meta.session_id;
    cb(payload + sizeof(meta), (uint8_t)(len - sizeof(meta)));
    s_callback_session_id = previous_callback_id;
  }
}

static void on_session_lost_stream(spi_id_t id, const uint8_t *payload, uint8_t len) {
  (void)id;
  if (len < sizeof(spi_session_lost_t))
    return;

  spi_session_lost_t lost;
  memcpy(&lost, payload, sizeof(lost));

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (lost.session_id == s_state.session_id && s_state.session_id != SPI_SESSION_INVALID_ID) {
    notify_lost_locked("slave watchdog");
  }
  xSemaphoreGive(s_mutex);
}

static void heartbeat_task(void *arg) {
  uint32_t session_id = (uint32_t)(uintptr_t)arg;
  uint8_t consecutive_fails = 0;
  uint32_t acknowledged_seq = 0;
  TickType_t last_attempt = xTaskGetTickCount();

  while (1) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool still_mine = (s_state.session_id == session_id) && !s_state.stop_requested;
    uint32_t interval_ms = s_state.ack_interval_ms;
    xSemaphoreGive(s_mutex);
    if (!still_mine)
      break;
    uint32_t wait_ms = interval_ms != 0 ? interval_ms : HEARTBEAT_INTERVAL_MS;
    TickType_t wait_ticks = pdMS_TO_TICKS(wait_ms);
    TickType_t elapsed = xTaskGetTickCount() - last_attempt;
    TickType_t keepalive_ticks = pdMS_TO_TICKS(HEARTBEAT_INTERVAL_MS);
    TickType_t remaining = elapsed >= keepalive_ticks ? 0 : keepalive_ticks - elapsed;
    if (wait_ticks > remaining)
      wait_ticks = remaining;
    if (wait_ticks != 0)
      ulTaskNotifyTake(pdTRUE, wait_ticks);

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    still_mine = (s_state.session_id == session_id) && !s_state.stop_requested;
    interval_ms = s_state.ack_interval_ms;
    spi_heartbeat_req_t req = {.session_id = session_id,
                               .last_acked_seq = s_state.last_received_seq};
    xSemaphoreGive(s_mutex);
    if (!still_mine)
      break;
    elapsed = xTaskGetTickCount() - last_attempt;
    bool keepalive_due = elapsed >= pdMS_TO_TICKS(HEARTBEAT_INTERVAL_MS);
    bool ack_due = interval_ms != 0 && consecutive_fails == 0 &&
                   req.last_acked_seq != acknowledged_seq && elapsed >= pdMS_TO_TICKS(interval_ms);
    if (!keepalive_due && !ack_due)
      continue;

    spi_header_t resp_header = {0};
    spi_heartbeat_resp_t resp = {0};
    esp_err_t ret = spi_bridge_send_command(SPI_ID_SESSION_HEARTBEAT,
                                            (uint8_t *)&req,
                                            sizeof(req),
                                            &resp_header,
                                            (uint8_t *)&resp,
                                            sizeof(resp),
                                            HEARTBEAT_TIMEOUT_MS);
    last_attempt = xTaskGetTickCount();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    still_mine = (s_state.session_id == session_id) && !s_state.stop_requested;
    xSemaphoreGive(s_mutex);
    if (!still_mine)
      break;
    bool ok = (ret == ESP_OK) && (resp.alive != 0);
    if (ok) {
      consecutive_fails = 0;
      acknowledged_seq = req.last_acked_seq;
      continue;
    }

    consecutive_fails++;
    ESP_LOGW(TAG,
             "Heartbeat fail %u/%d for session 0x%08lx",
             consecutive_fails,
             HEARTBEAT_FAIL_LIMIT,
             (unsigned long)session_id);
    led_signal_warning();
    if (consecutive_fails >= HEARTBEAT_FAIL_LIMIT) {
      xSemaphoreTake(s_mutex, portMAX_DELAY);
      if (s_state.session_id == session_id) {
        notify_lost_locked("heartbeat fail limit");
      }
      xSemaphoreGive(s_mutex);
      break;
    }
  }

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_state.session_id == session_id)
    s_state.heartbeat_task = NULL;
  xSemaphoreGive(s_mutex);
  vTaskDelete(NULL);
}

void spi_session_init(void) {
  if (s_initialized)
    return;
  resource_mgr_init();
  s_mutex = xSemaphoreCreateMutex();
  spi_bridge_register_stream_cb(SPI_ID_SESSION_LOST, on_session_lost_stream);
  s_initialized = true;
  ESP_LOGI(TAG, "Session client started");
  led_signal_info();
}

static uint32_t start_session(spi_id_t op_id,
                              const uint8_t *params,
                              uint8_t params_len,
                              spi_session_stream_cb_t on_stream,
                              spi_session_lost_cb_t on_lost,
                              res_handle_t borrowed_lease) {
  if (!s_initialized)
    spi_session_init();

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_state.session_id != SPI_SESSION_INVALID_ID && s_state.stop_requested) {
    xSemaphoreGive(s_mutex);
    return SPI_SESSION_INVALID_ID;
  }
  if (s_state.session_id != SPI_SESSION_INVALID_ID) {
    ESP_LOGW(TAG,
             "Replacing active session 0x%08lx with new start of op 0x%02X",
             (unsigned long)s_state.session_id,
             op_id);
    led_signal_warning();
    notify_lost_locked("preempted by local start");
  }
  xSemaphoreGive(s_mutex);

  // Reserve the radio for the UI/firmware path. spi_session is generic (WiFi and
  // BLE sessions both flow through it), so pick the resource from the op category.
  // This preempts a lower-priority app holding it (its session is stopped) and is
  // refused only if a higher-or-equal owner holds it.
  res_id_t res_id = (SPI_CMD_CAT(op_id) == SPI_CAT_BT) ? RES_BLE : RES_WIFI;
  res_request_t res_req = {.id = res_id,
                           .lane = RES_LANE_MAIN,
                           .owner_kind = RES_OWNER_UI,
                           .owner_task = NULL,
                           .allow_preempt = true,
                           .on_revoke = session_res_revoked,
                           .user = NULL};
  bool is_borrowed = borrowed_lease != RES_HANDLE_NONE;
  res_handle_t new_handle = borrowed_lease;
  if ((!is_borrowed && resource_acquire(&res_req, &new_handle) != ESP_OK) ||
      (is_borrowed && !resource_handle_valid(new_handle))) {
    ESP_LOGW(TAG, "WiFi radio busy; cannot start op 0x%04X", op_id);
    led_signal_error();
    return SPI_SESSION_INVALID_ID;
  }

  spi_header_t resp_header = {0};
  spi_session_resp_t resp = {0};
  uint32_t generation = spi_bridge_link_generation();
  esp_err_t ret = spi_bridge_send_command(op_id,
                                          params,
                                          params_len,
                                          &resp_header,
                                          (uint8_t *)&resp,
                                          sizeof(resp),
                                          spi_bridge_get_timeout(op_id));
  if (ret != ESP_OK) {
    if (resp_header.sync == SPI_SYNC_BYTE && resp_header.type == SPI_TYPE_RESP)
      ESP_LOGE(TAG, "START op 0x%04X rejected by C5: %s", op_id, esp_err_to_name(ret));
    else
      ESP_LOGE(TAG,
               "START op 0x%04X transport/local error: %s (alive=%d generation=%lu/%lu)",
               op_id,
               esp_err_to_name(ret),
               spi_bridge_is_alive(),
               (unsigned long)generation,
               (unsigned long)spi_bridge_link_generation());
    led_signal_error();
    if (!is_borrowed)
      resource_release(new_handle);
    return SPI_SESSION_INVALID_ID;
  }
  if (resp.session_id == SPI_SESSION_INVALID_ID) {
    ESP_LOGE(TAG, "START op 0x%04X did not return a session id", op_id);
    led_signal_error();
    if (!is_borrowed)
      resource_release(new_handle);
    return SPI_SESSION_INVALID_ID;
  }

  // A higher-priority owner may have taken the radio while the start was in
  // flight. If so our grant is gone: stop the just-started session and bail
  // rather than leave the C5 running an orphan the manager no longer tracks.
  if (!resource_handle_valid(new_handle)) {
    ESP_LOGW(TAG, "radio taken during start of op 0x%04X; dropping session", op_id);
    spi_session_stop_req_t drop = {.session_id = resp.session_id};
    spi_bridge_send_command(SPI_ID_SESSION_STOP,
                            (uint8_t *)&drop,
                            sizeof(drop),
                            NULL,
                            NULL,
                            0,
                            spi_bridge_get_timeout(SPI_ID_SESSION_STOP));
    return SPI_SESSION_INVALID_ID;
  }

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (generation != spi_bridge_link_generation()) {
    xSemaphoreGive(s_mutex);
    if (!is_borrowed)
      resource_release(new_handle);
    return SPI_SESSION_INVALID_ID;
  }
  s_state.session_id = resp.session_id;
  s_state.op_id = op_id;
  s_state.last_received_seq = 0;
  s_state.ack_interval_ms = 0;
  s_state.on_stream = on_stream;
  s_state.on_lost = on_lost;
  s_state.stop_requested = false;
  s_res_handle = is_borrowed ? RES_HANDLE_NONE : new_handle;
  spi_bridge_register_stream_cb(op_id, on_session_stream);
  BaseType_t ok = xTaskCreatePinnedToCore(heartbeat_task,
                                          "spi_session_hb",
                                          HEARTBEAT_STACK_SIZE,
                                          (void *)(uintptr_t)resp.session_id,
                                          SYS_PRIO_SERVICE_HI,
                                          &s_state.heartbeat_task,
                                          SYS_CORE_RADIO);
  uint32_t session_id = s_state.session_id;
  xSemaphoreGive(s_mutex);

  if (ok != pdPASS) {
    ESP_LOGE(TAG, "Failed to create heartbeat task");
    led_signal_error();
    spi_session_stop(session_id);
    return SPI_SESSION_INVALID_ID;
  }

  ESP_LOGI(TAG, "Session 0x%08lx started for op 0x%04X", (unsigned long)session_id, op_id);
  led_signal_info();
  return session_id;
}

uint32_t spi_session_start(spi_id_t op_id,
                           const uint8_t *params,
                           uint8_t params_len,
                           spi_session_stream_cb_t on_stream,
                           spi_session_lost_cb_t on_lost) {
  return start_session(op_id, params, params_len, on_stream, on_lost, RES_HANDLE_NONE);
}

uint32_t spi_session_start_ap_monitor(const uint8_t *params,
                                      uint8_t params_len,
                                      res_handle_t lease,
                                      spi_session_stream_cb_t on_stream,
                                      spi_session_lost_cb_t on_lost) {
  if (lease == RES_HANDLE_NONE || !resource_handle_valid(lease) || params == NULL ||
      params_len != AP_MONITOR_PARAMS_SIZE || params[AP_MONITOR_CHANNEL_INDEX] != 0 ||
      params[AP_MONITOR_MODE_INDEX] > 1 || params[AP_MONITOR_BAND_INDEX] != SPI_WIFI_BAND_DUAL ||
      params[AP_MONITOR_PRESERVE_INDEX] != 1)
    return SPI_SESSION_INVALID_ID;
  return start_session(SPI_ID_WIFI_APP_SNIFFER, params, params_len, on_stream, on_lost, lease);
}

esp_err_t spi_session_set_ack_interval(uint32_t session_id, uint32_t interval_ms) {
  if (interval_ms != 0 &&
      (interval_ms < ACK_INTERVAL_MIN_MS || interval_ms > HEARTBEAT_INTERVAL_MS))
    return ESP_ERR_INVALID_ARG;
  if (s_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (session_id == SPI_SESSION_INVALID_ID || s_state.session_id != session_id ||
      s_state.stop_requested) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_NOT_FOUND;
  }
  if (s_state.op_id != SPI_ID_WIFI_APP_SNIFFER || s_state.on_stream == NULL) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_NOT_SUPPORTED;
  }
  s_state.ack_interval_ms = interval_ms;
  if (s_state.heartbeat_task != NULL)
    xTaskNotifyGive(s_state.heartbeat_task);
  xSemaphoreGive(s_mutex);
  return ESP_OK;
}

esp_err_t spi_session_stop(uint32_t session_id) {
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_state.session_id != session_id || session_id == SPI_SESSION_INVALID_ID) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_NOT_FOUND;
  }
  if (s_state.stop_in_flight) {
    xSemaphoreGive(s_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  s_state.stop_in_flight = true;
  bool first_stop = !s_state.stop_requested;
  s_state.stop_requested = true;
  if (first_stop && s_state.heartbeat_task != NULL)
    xTaskNotifyGive(s_state.heartbeat_task);
  xSemaphoreGive(s_mutex);

  spi_session_stop_req_t req = {.session_id = session_id};
  esp_err_t stop_error = spi_bridge_send_command(SPI_ID_SESSION_STOP,
                                                 (uint8_t *)&req,
                                                 sizeof(req),
                                                 NULL,
                                                 NULL,
                                                 0,
                                                 spi_bridge_get_timeout(SPI_ID_SESSION_STOP));

  if (stop_error != ESP_OK && stop_error != ESP_ERR_NOT_FOUND) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_state.session_id == session_id)
      s_state.stop_in_flight = false;
    xSemaphoreGive(s_mutex);
    return stop_error;
  }

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  if (s_state.session_id == session_id) {
    spi_bridge_unregister_stream_cb(s_state.op_id);
    memset(&s_state, 0, sizeof(s_state));
    resource_release(s_res_handle);
    s_res_handle = RES_HANDLE_NONE;
  }
  xSemaphoreGive(s_mutex);

  ESP_LOGI(TAG, "Session 0x%08lx stopped", (unsigned long)session_id);
  led_signal_info();
  return ESP_OK;
}

bool spi_session_is_active(uint32_t session_id) {
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  bool active = (s_state.session_id == session_id) && (session_id != SPI_SESSION_INVALID_ID);
  xSemaphoreGive(s_mutex);
  return active;
}
