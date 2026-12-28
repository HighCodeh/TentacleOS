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

#include "quartermaster_node.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "power_manager.h"
#include "resource_mgr.h"
#include "spi_bridge.h"
#include "sys_prio.h"
#include "led_control.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#define NODE_STACK 4096U
static const char *TAG = "QUARTERMASTER_NODE";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static qm_node_view_t s_view;
static atomic_bool s_active, s_stop;
static atomic_uint s_owner, s_poll, s_pair;
static uint32_t millis(void) {
  return (uint32_t)(esp_timer_get_time() / 1000U);
}
void quartermaster_node_snapshot(qm_node_view_t *out) {
  if (!out) {
    return;
  }
  portENTER_CRITICAL(&s_lock);
  *out = s_view;
  portEXIT_CRITICAL(&s_lock);
  out->version = 1;
  out->active = atomic_load(&s_active);
  out->owner = out->active ? atomic_load(&s_owner) : QUARTERMASTER_OWNER_NONE;
}
static esp_err_t rpc(unsigned action, unsigned value, qm_node_view_t *out) {
  uint8_t payload[2] = {(uint8_t)action, (uint8_t)value};
  spi_header_t response = {0};
  esp_err_t error = spi_bridge_send_command(action == 3 ? SPI_ID_WIFI_QM_NODE_STATUS
                                                        : SPI_ID_WIFI_QM_NODE_CONTROL,
                                            action == 3 ? NULL : payload,
                                            action == 3 ? 0 : 2,
                                            &response,
                                            (uint8_t *)out,
                                            sizeof(*out),
                                            1000);
  if (error != ESP_OK)
    return error;
  return response.length == sizeof(*out) && out->version == 1 &&
                 out->state <= QM_NODE_UNSUPPORTED && out->count <= QM_NODE_CORES &&
                 out->pending <= QM_NODE_PENDING && memchr(out->message, 0, sizeof(out->message))
             ? ESP_OK
             : ESP_FAIL;
}
static void revoked(void *context) {
  (void)context;
  atomic_store(&s_stop, true);
}
static void worker(void *argument) {
  (void)argument;
  qm_node_view_t view = {0};
  res_handle_t wifi = RES_HANDLE_NONE;
  bool power = false, started = false;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  power = true;
  res_request_t request = {.id = RES_WIFI,
                           .lane = RES_LANE_MAIN,
                           .owner_kind = atomic_load(&s_owner) == QUARTERMASTER_OWNER_NATIVE
                                             ? RES_OWNER_UI
                                             : RES_OWNER_COMPANION,
                           .allow_preempt = false,
                           .on_revoke = revoked};
  error = resource_acquire(&request, &wifi);
  if (error != ESP_OK)
    goto cleanup;
  /* Treat an ambiguous start as owned until a STOP/status exchange confirms cleanup. */
  started = true;
  error = rpc(QM_NODE_START, s_view.kind, &view);
  if (error == ESP_ERR_INVALID_STATE || error == ESP_ERR_INVALID_ARG ||
      error == ESP_ERR_NOT_SUPPORTED)
    started = false;
  if (error != ESP_OK)
    goto cleanup;
  while (!atomic_load(&s_stop) && resource_handle_valid(wifi)) {
    if (atomic_load(&s_owner) == QUARTERMASTER_OWNER_COMPANION &&
        millis() - atomic_load(&s_poll) > QM_NODE_LEASE_MS)
      break;
    unsigned pair = atomic_exchange(&s_pair, QM_NODE_CORES);
    error = rpc(pair < QM_NODE_CORES ? QM_NODE_PAIR : 3, pair, &view);
    if (error != ESP_OK)
      break;
    portENTER_CRITICAL(&s_lock);
    s_view = view;
    portEXIT_CRITICAL(&s_lock);
    if (!view.active)
      break;
    vTaskDelay(pdMS_TO_TICKS(250));
  }
cleanup:
  if (started) {
    portENTER_CRITICAL(&s_lock);
    s_view.state = QM_NODE_STOPPING;
    portEXIT_CRITICAL(&s_lock);
    while (rpc(QM_NODE_STOP, 0, &view) != ESP_OK || view.active)
      vTaskDelay(pdMS_TO_TICKS(250));
  }
  if (wifi != RES_HANDLE_NONE)
    resource_release(wifi);
  if (power)
    power_manager_no_sleep_release();
  portENTER_CRITICAL(&s_lock);
  if (started)
    s_view = view;
  if (error != ESP_OK) {
    s_view.state = QM_NODE_ERROR;
    const char *message = error == ESP_ERR_NOT_SUPPORTED   ? "C5 node firmware unavailable"
                          : error == ESP_ERR_INVALID_STATE ? "Stop drive / Wi-Fi before node mode"
                          : error == ESP_ERR_TIMEOUT       ? "C5 did not respond / node stopped"
                                                           : "Node service failed / retry start";
    snprintf(s_view.message, sizeof(s_view.message), "%s", message);
  }
  s_view.active = 0;
  portEXIT_CRITICAL(&s_lock);
  atomic_store(&s_active, false);
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Node stopped");
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Node stopped: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  vTaskDeleteWithCaps(NULL);
}
esp_err_t quartermaster_node_control(quartermaster_owner_t owner, unsigned action, unsigned value) {
  if (!quartermaster_owner_valid(owner) || action > QM_NODE_PAIR)
    return ESP_ERR_INVALID_ARG;
  if (action == QM_NODE_STOP) {
    if (atomic_load(&s_active) && atomic_load(&s_owner) != (unsigned)owner)
      return ESP_ERR_INVALID_STATE;
    atomic_store(&s_stop, true);
    return ESP_OK;
  }
  if (action == QM_NODE_PAIR) {
    if (value >= QM_NODE_CORES || !atomic_load(&s_active) ||
        atomic_load(&s_owner) != (unsigned)owner)
      return ESP_ERR_INVALID_STATE;
    atomic_store(&s_pair, value);
    return ESP_OK;
  }
  if (value >= QM_NODE_KIND_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (atomic_load(&s_active))
    return ESP_ERR_INVALID_STATE;
  if (quartermaster_service_active())
    return ESP_ERR_INVALID_STATE;
  if (atomic_exchange(&s_active, true))
    return ESP_ERR_INVALID_STATE;
  atomic_store(&s_owner, owner);
  atomic_store(&s_poll, millis());
  atomic_store(&s_stop, false);
  atomic_store(&s_pair, QM_NODE_CORES);
  portENTER_CRITICAL(&s_lock);
  memset(&s_view, 0, sizeof(s_view));
  s_view.kind = value;
  s_view.state = QM_NODE_SEARCHING;
  snprintf(s_view.message, sizeof(s_view.message), "Starting node radio");
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCoreWithCaps(worker,
                                      "qm_node",
                                      NODE_STACK,
                                      NULL,
                                      SYS_PRIO_BACKGROUND,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    atomic_store(&s_active, false);
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
void quartermaster_node_cancel(quartermaster_owner_t owner) {
  quartermaster_node_control(owner, QM_NODE_STOP, 0);
}
void quartermaster_node_keepalive(void) {
  atomic_store(&s_poll, millis());
}
