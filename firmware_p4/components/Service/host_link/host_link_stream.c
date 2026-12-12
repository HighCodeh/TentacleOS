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

// Companion streaming + heartbeat proxy. The app starts a long-running op (the
// WiFi sniffer) over the host link; this module runs it through the existing
// spi_session model and forwards every record to the app as a STREAM frame.
// Two-level liveness: the app heartbeats the P4 here; the spi_session layer
// keeps heartbeating the C5 on its own. If the app goes silent (watchdog) or
// the link drops, we stop the session, which stops the P4→C5 heartbeat → the
// C5 watchdog reaps it.

#include "host_link_stream.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "host_link.h"
#include "host_link_web.h"
#include "host_link_wifi_capture.h"
#include "led_control.h"
#include "spi_protocol.h"
#include "spi_session.h"

static const char *TAG = "HOST_LINK_STREAM";

#define STREAM_APP_TIMEOUT_MS   6000 // tear down if no app heartbeat within this
#define STREAM_WATCHDOG_TICK_MS 1000
#define STREAM_WD_TASK_STK      3072
#define STREAM_HEARTBEAT_BYTES  8U
#define STREAM_STOP_BYTES       4U

static SemaphoreHandle_t s_lock = NULL;
static uint32_t s_session_id = SPI_SESSION_INVALID_ID;
static uint16_t s_session_op = 0;
static uint32_t s_generation = 0;
static int64_t s_last_app_hb_us = 0;
static TaskHandle_t s_watchdog = NULL;
static uint32_t s_stopping_count;
static bool s_cleanup_pending;

static void on_stream(const uint8_t *data, uint8_t len);
static void on_lost(uint32_t session_id, spi_id_t op_id);
static void watchdog_task(void *arg);

esp_err_t host_link_stream_init(void) {
  if (s_lock == NULL) {
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL)
      return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

static void stop_locked(void) {
  if (s_session_id != SPI_SESSION_INVALID_ID && s_stopping_count == 0) {
    uint32_t sid = s_session_id;
    s_stopping_count++;
    xSemaphoreGive(s_lock);
    esp_err_t error = spi_session_stop(sid);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_stopping_count--;
    if (s_session_id == sid) {
      s_cleanup_pending = error != ESP_OK && error != ESP_ERR_NOT_FOUND;
      if (!s_cleanup_pending) {
        s_session_id = SPI_SESSION_INVALID_ID;
        s_session_op = 0;
        s_generation = 0;
      }
    }
  }
}

bool host_stream_is_active(void) {
  if (s_lock == NULL)
    return false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  bool is_active = s_session_id != SPI_SESSION_INVALID_ID || s_stopping_count != 0;
  xSemaphoreGive(s_lock);
  return is_active;
}

void host_stream_teardown(void) {
  if (s_lock == NULL)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  stop_locked();
  xSemaphoreGive(s_lock);
}

uint8_t host_stream_start(uint16_t cmd,
                          const uint8_t *payload,
                          uint16_t plen,
                          uint8_t *out_data,
                          uint16_t out_cap,
                          uint16_t *out_len) {
  if (host_wifi_capture_is_active())
    return SPI_STATUS_BUSY;
  if (out_len == NULL || out_data == NULL || (plen != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_len = 0;
  if (out_cap < sizeof(uint32_t)) {
    return SPI_STATUS_ERROR;
  }
  if (plen > SPI_MAX_PAYLOAD) {
    return SPI_STATUS_INVALID_ARG;
  }

  if (s_lock == NULL)
    return SPI_STATUS_ERROR;
  if (s_watchdog == NULL && xTaskCreatePinnedToCore(watchdog_task,
                                                    "hl_stream_wd",
                                                    STREAM_WD_TASK_STK,
                                                    NULL,
                                                    SYS_PRIO_SERVICE_LO,
                                                    &s_watchdog,
                                                    SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot allocate stream liveness watchdog");
    led_signal_error();
    return SPI_STATUS_ERROR;
  }

  // spi_session takes one global session; replace any prior one we held.
  host_stream_teardown();
  if (host_stream_is_active())
    return SPI_STATUS_BUSY;

  res_handle_t web_lease = host_link_web_get_wifi_lease();
  uint32_t sid;
  if (web_lease != RES_HANDLE_NONE && cmd == SPI_ID_WIFI_APP_SNIFFER)
    sid = spi_session_start_ap_monitor(payload, (uint8_t)plen, web_lease, on_stream, on_lost);
  else
    sid = spi_session_start(cmd, payload, (uint8_t)plen, on_stream, on_lost);
  if (sid == SPI_SESSION_INVALID_ID) {
    return SPI_STATUS_ERROR;
  }

  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_session_id = sid;
  s_session_op = cmd;
  s_generation = host_link_output_generation();
  s_cleanup_pending = false;
  s_last_app_hb_us = esp_timer_get_time();
  xSemaphoreGive(s_lock);

  memcpy(out_data, &sid, sizeof(sid));
  *out_len = sizeof(sid);
  ESP_LOGI(TAG, "Stream session 0x%08lx started for op 0x%04X", (unsigned long)sid, cmd);
  return SPI_STATUS_OK;
}

uint8_t host_stream_session_ctrl(uint16_t cmd,
                                 const uint8_t *payload,
                                 uint16_t plen,
                                 uint8_t *out_data,
                                 uint16_t out_cap,
                                 uint16_t *out_len) {
  if (out_len == NULL || payload == NULL || s_lock == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_len = 0;
  if ((cmd == SPI_ID_SESSION_HEARTBEAT &&
       (plen != STREAM_HEARTBEAT_BYTES || out_data == NULL || out_cap < 1)) ||
      (cmd == SPI_ID_SESSION_STOP && plen != STREAM_STOP_BYTES))
    return SPI_STATUS_INVALID_ARG;
  if (cmd != SPI_ID_SESSION_HEARTBEAT && cmd != SPI_ID_SESSION_STOP)
    return SPI_STATUS_UNSUPPORTED;
  uint32_t session_id = SPI_SESSION_INVALID_ID;
  memcpy(&session_id, payload, sizeof(session_id));
  xSemaphoreTake(s_lock, portMAX_DELAY);
  bool is_current = session_id == s_session_id;
  bool is_recovery_stop = cmd == SPI_ID_SESSION_STOP && session_id == SPI_SESSION_INVALID_ID;
  xSemaphoreGive(s_lock);
  if (!is_current && !is_recovery_stop)
    return SPI_STATUS_INVALID_ARG;

  switch (cmd) {
    case SPI_ID_SESSION_HEARTBEAT: {
      // App proved it is alive; refresh the deadline. The P4 keeps the C5
      // session alive via spi_session's own heartbeat, so we do not relay.
      xSemaphoreTake(s_lock, portMAX_DELAY);
      s_last_app_hb_us = esp_timer_get_time();
      bool active = (s_session_id != SPI_SESSION_INVALID_ID);
      xSemaphoreGive(s_lock);
      if (out_cap >= 1) {
        out_data[0] = active ? 1 : 0; // mirrors spi_heartbeat_resp_t.alive
        *out_len = 1;
      }
      return SPI_STATUS_OK;
    }

    case SPI_ID_SESSION_STOP:
      host_stream_teardown();
      return host_stream_is_active() ? SPI_STATUS_BUSY : SPI_STATUS_OK;

    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}

// spi_session callback: meta already stripped; for the sniffer this is
// spi_wifi_sniffer_frame_t fragments. Push them to the app verbatim.
static void on_stream(const uint8_t *data, uint8_t len) {
  uint16_t op;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  op = s_session_op;
  uint32_t generation = s_generation;
  bool active =
      (s_session_id != SPI_SESSION_INVALID_ID && spi_session_callback_id() == s_session_id);
  xSemaphoreGive(s_lock);
  if (!active) {
    return;
  }
  host_link_emit_stream_generation(generation, SPI_CMD_CAT(op), SPI_CMD_OP(op), data, len);
}

static void on_lost(uint32_t session_id, spi_id_t op_id) {
  // The C5 (or a preempting start) ended the session. Tell the app the stream
  // is over via a SESSION/LOST STREAM frame, then clear local state.
  xSemaphoreTake(s_lock, portMAX_DELAY);
  bool was_ours = (op_id == s_session_op && session_id == s_session_id &&
                   s_session_id != SPI_SESSION_INVALID_ID);
  uint32_t generation = s_generation;
  if (was_ours) {
    s_session_id = SPI_SESSION_INVALID_ID;
    s_session_op = 0;
    s_generation = 0;
    s_cleanup_pending = false;
  }
  xSemaphoreGive(s_lock);

  if (was_ours) {
    host_link_emit_stream_generation(
        generation, SPI_CAT_SESSION, SPI_CMD_OP(SPI_ID_SESSION_LOST), NULL, 0);
  }
}

static void watchdog_task(void *arg) {
  (void)arg;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(STREAM_WATCHDOG_TICK_MS));

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool active = (s_session_id != SPI_SESSION_INVALID_ID);
    int64_t since_us = esp_timer_get_time() - s_last_app_hb_us;
    bool stale = active && (s_cleanup_pending || since_us > (int64_t)STREAM_APP_TIMEOUT_MS * 1000);
    if (stale) {
      ESP_LOGW(TAG, "App heartbeat stale; tearing down stream session");
      stop_locked();
    }
    xSemaphoreGive(s_lock);
  }
}
