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

#include "host_link_web.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link.h"
#include "host_link_ble.h"
#include "host_link_sec.h"
#include "power_manager.h"
#include "resource_mgr.h"
#include "spi_bridge.h"
#include "sys_prio.h"

static const char *TAG = "HOST_LINK_WEB";

#define WEB_TASK_STACK     4096
#define WEB_POLL_MS        100
#define WEB_SPI_TIMEOUT_MS 1000
#define WEB_STOP_RETRY_MS  250
#define WEB_RX_BURST       16
#define WEB_RX_INPUT_MAX   512
#define WEB_FAILURE_LIMIT  3
#define WEB_CREDIT_WAIT_US 3000000LL
#define WEB_US_PER_MS      1000
#define WEB_CREDIT_POLL_MS 10

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static host_link_web_snapshot_t s_snapshot;
static atomic_bool s_want_active;
static atomic_bool s_io_failed;
static uint32_t s_session;
static uint32_t s_rx_session;
static uint16_t s_rx_offset;
static uint16_t s_rx_total;

static res_handle_t s_wifi_lease = RES_HANDLE_NONE;

static void transport_task(void *context);
static void write_frame(uint32_t generation, const uint8_t *frame, size_t length);

static void set_state(host_link_web_state_t state, esp_err_t error);
static esp_err_t receive_input(uint32_t session);
static void report_io_failure(const char *stage, esp_err_t error);

res_handle_t host_link_web_get_wifi_lease(void) {
  portENTER_CRITICAL(&s_lock);
  res_handle_t lease = s_snapshot.state == HOST_LINK_WEB_CONNECTED && atomic_load(&s_want_active)
                           ? s_wifi_lease
                           : RES_HANDLE_NONE;
  portEXIT_CRITICAL(&s_lock);
  return lease;
}

esp_err_t host_link_web_start(void) {
  if (host_link_ble_is_active())
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = host_link_start_worker();
  if (error != ESP_OK)
    return error;
  portENTER_CRITICAL(&s_lock);
  if (s_snapshot.is_worker_active) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_snapshot =
      (host_link_web_snapshot_t){.state = HOST_LINK_WEB_STARTING, .is_worker_active = true};
  s_session = 0;
  s_rx_session = 0;
  s_rx_offset = s_rx_total = 0;
  atomic_store(&s_want_active, true);
  atomic_store(&s_io_failed, false);
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(transport_task,
                              "hl_web",
                              WEB_TASK_STACK,
                              NULL,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    atomic_store(&s_want_active, false);
    portENTER_CRITICAL(&s_lock);
    s_snapshot.is_worker_active = false;
    s_snapshot.state = HOST_LINK_WEB_ERROR;
    s_snapshot.error = ESP_ERR_NO_MEM;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Cannot allocate WebUI relay task");
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

void host_link_web_stop(void) {
  atomic_store(&s_want_active, false);
  host_link_session_release(write_frame);
}

void host_link_web_get_snapshot(host_link_web_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_snapshot = s_snapshot;
  portEXIT_CRITICAL(&s_lock);
}

bool host_link_web_is_active(void) {
  portENTER_CRITICAL(&s_lock);
  bool is_active = s_snapshot.is_worker_active;
  portEXIT_CRITICAL(&s_lock);
  return is_active;
}

static void set_state(host_link_web_state_t state, esp_err_t error) {
  portENTER_CRITICAL(&s_lock);
  s_snapshot.state = state;
  s_snapshot.error = error;
  portEXIT_CRITICAL(&s_lock);
}

static void transport_task(void *context) {
  (void)context;
  res_handle_t resource = RES_HANDLE_NONE;
  bool has_power = false;
  bool has_server = false;
  bool has_core = false;
  bool has_reservation = false;
  esp_err_t error = ESP_OK;
  res_request_t request = {.id = RES_WIFI,
                           .lane = RES_LANE_MAIN,
                           .owner_kind = RES_OWNER_COMPANION,
                           .allow_preempt = false};
  error = resource_acquire(&request, &resource);
  if (error != ESP_OK)
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  s_wifi_lease = resource;
  portEXIT_CRITICAL(&s_lock);
  error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  has_power = true;
  host_link_mark_web_writer(write_frame);
  if (!host_link_transport_reserve(write_frame)) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  has_reservation = true;
  if (!host_link_session_acquire(write_frame)) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  has_core = true;
  // A lost START response can still mean the listener was started on the C5.
  has_server = true;
  error =
      spi_bridge_send_command(SPI_ID_HOST_WEB_START, NULL, 0, NULL, NULL, 0, WEB_SPI_TIMEOUT_MS);
  if (error != ESP_OK)
    goto cleanup;
  set_state(HOST_LINK_WEB_WAITING, ESP_OK);
  unsigned failures = 0;
  while (atomic_load(&s_want_active)) {
    portENTER_CRITICAL(&s_lock);
    uint32_t session = s_session;
    portEXIT_CRITICAL(&s_lock);
    spi_host_web_poll_t poll = {.session = session,
                                .authenticated = host_link_session_owns(write_frame) &&
                                                 host_link_sec_is_authenticated()};
    spi_host_web_status_t status = {0};
    spi_header_t response = {0};
    error = spi_bridge_send_command(SPI_ID_HOST_WEB_STATUS,
                                    (uint8_t *)&poll,
                                    sizeof(poll),
                                    &response,
                                    (uint8_t *)&status,
                                    sizeof(status),
                                    WEB_SPI_TIMEOUT_MS);
    if (error != ESP_OK || response.length != sizeof(status)) {
      if (++failures >= WEB_FAILURE_LIMIT) {
        if (error == ESP_OK)
          error = ESP_ERR_INVALID_RESPONSE;
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(WEB_POLL_MS));
      continue;
    }
    failures = 0;
    bool had_io_failure = atomic_exchange(&s_io_failed, false);
    if (had_io_failure && status.connected && status.session == session) {
      error = ESP_FAIL;
      break;
    }
    if (!status.running) {
      error = ESP_ERR_INVALID_STATE;
      break;
    }
    if ((!status.connected && session != 0) || (status.connected && status.session != session)) {
      host_link_reset_rx();
      portENTER_CRITICAL(&s_lock);
      s_session = status.connected ? status.session : 0;
      portEXIT_CRITICAL(&s_lock);
      session = status.connected ? status.session : 0;
    }
    portENTER_CRITICAL(&s_lock);
    memcpy(s_snapshot.address, status.address, sizeof(s_snapshot.address));
    s_snapshot.address[sizeof(s_snapshot.address) - 1] = '\0';
    portEXIT_CRITICAL(&s_lock);
    if (!host_link_session_owns(write_frame)) {
      error = ESP_ERR_INVALID_STATE;
      break;
    }
    if (session != 0) {
      error = receive_input(session);
      if (error != ESP_OK)
        report_io_failure("receiving input", error);
    }
    set_state(host_link_sec_is_authenticated() ? HOST_LINK_WEB_CONNECTED : HOST_LINK_WEB_WAITING,
              ESP_OK);
    vTaskDelay(pdMS_TO_TICKS(WEB_POLL_MS));
  }
cleanup:
  atomic_store(&s_want_active, false);
  set_state(HOST_LINK_WEB_STOPPING, error);
  host_link_session_release(write_frame);
  if (has_server) {
    esp_err_t stop_error;
    do {
      stop_error =
          spi_bridge_send_command(SPI_ID_HOST_WEB_STOP, NULL, 0, NULL, NULL, 0, WEB_SPI_TIMEOUT_MS);
      if (stop_error != ESP_OK) {
        set_state(HOST_LINK_WEB_STOPPING, stop_error);
        vTaskDelay(pdMS_TO_TICKS(WEB_STOP_RETRY_MS));
      }
    } while (stop_error != ESP_OK);
  }
  while (has_core && !host_link_session_is_retired())
    vTaskDelay(pdMS_TO_TICKS(WEB_POLL_MS));
  if (has_reservation) {
    while (!host_link_transport_unreserve(write_frame))
      vTaskDelay(pdMS_TO_TICKS(WEB_POLL_MS));
  }
  portENTER_CRITICAL(&s_lock);
  s_wifi_lease = RES_HANDLE_NONE;
  portEXIT_CRITICAL(&s_lock);
  if (resource != RES_HANDLE_NONE)
    resource_release(resource);
  if (has_power)
    power_manager_no_sleep_release();
  portENTER_CRITICAL(&s_lock);
  s_session = 0;
  s_snapshot.is_worker_active = false;
  s_snapshot.state = error == ESP_OK ? HOST_LINK_WEB_IDLE : HOST_LINK_WEB_ERROR;
  s_snapshot.error = error;
  portEXIT_CRITICAL(&s_lock);
  if (error == ESP_OK)
    ESP_LOGI(TAG, "WebUI relay stopped");
  else
    ESP_LOGW(TAG, "WebUI relay stopped: %s", esp_err_to_name(error));
  vTaskDelete(NULL);
}

static esp_err_t receive_input(uint32_t session) {
  if (s_rx_session != session) {
    s_rx_session = session;
    s_rx_offset = 0;
    s_rx_total = 0;
  }
  for (unsigned count = 0; count < WEB_RX_BURST && atomic_load(&s_want_active); count++) {
    uint8_t data[SPI_MAX_PAYLOAD];
    spi_header_t response = {0};
    uint32_t generation = host_link_session_generation(write_frame);
    esp_err_t error = spi_bridge_send_command(SPI_ID_HOST_WEB_RX,
                                              (uint8_t *)&session,
                                              sizeof(session),
                                              &response,
                                              data,
                                              sizeof(data),
                                              WEB_SPI_TIMEOUT_MS);
    if (error != ESP_OK)
      return error;
    if (response.length == 0)
      return ESP_OK;
    if (response.length <= sizeof(spi_host_web_chunk_t))
      return ESP_ERR_INVALID_RESPONSE;
    spi_host_web_chunk_t header;
    memcpy(&header, data, sizeof(header));
    size_t payload_length = response.length - sizeof(header);
    if (header.session != session || header.total == 0 || header.total > WEB_RX_INPUT_MAX ||
        header.offset != s_rx_offset || header.offset >= header.total ||
        payload_length > header.total - header.offset ||
        (s_rx_offset != 0 && header.total != s_rx_total)) {
      s_rx_offset = 0;
      s_rx_total = 0;
      return ESP_ERR_INVALID_RESPONSE;
    }
    s_rx_total = header.total;
    s_rx_offset = header.offset + payload_length;
    if (s_rx_offset == s_rx_total) {
      s_rx_offset = 0;
      s_rx_total = 0;
    }
    if (!host_link_generation_matches(write_frame, generation))
      return ESP_ERR_INVALID_STATE;
    if (!host_link_feed(
            write_frame, generation, data + sizeof(header), response.length - sizeof(header)))
      return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

static void write_frame(uint32_t generation, const uint8_t *frame, size_t length) {
  if (frame == NULL || length == 0 || length > SPI_HOST_WEB_FRAME_MAX)
    return;
  portENTER_CRITICAL(&s_lock);
  uint32_t session = s_session;
  portEXIT_CRITICAL(&s_lock);
  if (session == 0)
    return;
  int64_t deadline = esp_timer_get_time() + WEB_CREDIT_WAIT_US;
  while (true) {
    if (!atomic_load(&s_want_active) || !host_link_generation_matches(write_frame, generation))
      return;
    spi_host_web_poll_t poll = {.session = session,
                                .authenticated = host_link_sec_is_authenticated()};
    spi_host_web_status_t status;
    spi_header_t response = {0};
    esp_err_t error = spi_bridge_send_command(SPI_ID_HOST_WEB_STATUS,
                                              (uint8_t *)&poll,
                                              sizeof(poll),
                                              &response,
                                              (uint8_t *)&status,
                                              sizeof(status),
                                              WEB_SPI_TIMEOUT_MS);
    if (error == ESP_ERR_INVALID_STATE && response.type == SPI_TYPE_RESP &&
        spi_header_cmd(&response) == SPI_ID_HOST_WEB_STATUS && response.length == 0 &&
        esp_timer_get_time() < deadline) {
      vTaskDelay(pdMS_TO_TICKS(WEB_CREDIT_POLL_MS));
      continue;
    }
    if (error != ESP_OK || response.length != sizeof(status) || status.session != session ||
        !status.connected) {
      report_io_failure("checking output credits",
                        error != ESP_OK ? error : ESP_ERR_INVALID_RESPONSE);
      return;
    }
    if (status.tx_credits > 0)
      break;
    if (esp_timer_get_time() >= deadline) {
      report_io_failure("waiting for output credits", ESP_ERR_TIMEOUT);
      return;
    }
    vTaskDelay(pdMS_TO_TICKS(WEB_CREDIT_POLL_MS));
  }
  for (size_t offset = 0; offset < length;) {
    if (!atomic_load(&s_want_active) || !host_link_generation_matches(write_frame, generation))
      return;
    uint8_t data[SPI_MAX_PAYLOAD];
    size_t chunk = length - offset;
    if (chunk > SPI_HOST_WEB_CHUNK_MAX)
      chunk = SPI_HOST_WEB_CHUNK_MAX;
    spi_host_web_chunk_t header = {.session = session, .offset = offset, .total = length};
    memcpy(data, &header, sizeof(header));
    memcpy(data + sizeof(header), frame + offset, chunk);
    int64_t remaining_us = deadline - esp_timer_get_time();
    if (remaining_us < WEB_US_PER_MS) {
      report_io_failure("sending output chunk", ESP_ERR_TIMEOUT);
      return;
    }
    uint32_t timeout_ms = (uint32_t)(remaining_us / WEB_US_PER_MS);
    if (timeout_ms > WEB_SPI_TIMEOUT_MS)
      timeout_ms = WEB_SPI_TIMEOUT_MS;
    spi_bridge_phase_t phase = SPI_BRIDGE_PHASE_LOCAL;
    esp_err_t error = spi_bridge_send_command_with_phase(
        SPI_ID_HOST_WEB_TX, data, sizeof(header) + chunk, NULL, NULL, 0, timeout_ms, &phase);
    if (error == ESP_ERR_TIMEOUT && phase == SPI_BRIDGE_PHASE_LOCK &&
        esp_timer_get_time() < deadline) {
      // The mutex was never acquired: keep the same unsent bytes and offset.
      vTaskDelay(pdMS_TO_TICKS(WEB_CREDIT_POLL_MS));
      continue;
    }
    if (error != ESP_OK) {
      report_io_failure("sending output chunk", error);
      return;
    }
    offset += chunk;
  }
}

static void report_io_failure(const char *stage, esp_err_t error) {
  if (!atomic_exchange(&s_io_failed, true))
    ESP_LOGW(TAG, "WebUI relay failed while %s: %s", stage, esp_err_to_name(error));
}
