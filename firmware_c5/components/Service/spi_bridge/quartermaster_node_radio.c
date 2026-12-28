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

#include "quartermaster_node_radio.h"
#include "qm_node.h"
#include "wifi_service.h"
#include "service_esp_now.h"
#include "esp_now.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define NODE_QUEUE_DEPTH  8U
#define NODE_SCAN_RECORDS 16U
#define NODE_STACK        6144U
#define NODE_P4_LEASE_MS  5000U
typedef struct {
  uint8_t source[6];
  int8_t rssi;
  uint16_t length;
  uint8_t data[QM_NODE_FRAME_BYTES];
} node_rx_t;
static const char *TAG = "QM_NODE";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool s_active, s_stop;
static atomic_bool s_tx_pending, s_tx_ok;
static uint8_t s_peer[6];
static uint32_t s_tx_started;
static atomic_uint s_poll, s_pair, s_rx_dropped;
static qm_node_view_t s_view;
static QueueHandle_t s_queue;
static StaticQueue_t s_queue_control;
static uint32_t millis(void) {
  return (uint32_t)(esp_timer_get_time() / 1000U);
}
bool quartermaster_node_radio_active(void) {
  return atomic_load(&s_active);
}
static void publish(qm_node_t *node) {
  node->view.active = atomic_load(&s_active);
  node->view.dropped += atomic_exchange(&s_rx_dropped, 0);
  portENTER_CRITICAL(&s_lock);
  s_view = node->view;
  portEXIT_CRITICAL(&s_lock);
}
static void receive(const esp_now_recv_info_t *info, const uint8_t *data, int length) {
  if (!info || !data || length < 5 || length > (int)QM_NODE_FRAME_BYTES)
    return;
  node_rx_t packet = {.length = (uint16_t)length, .rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0};
  memcpy(packet.source, info->src_addr, 6);
  memcpy(packet.data, data, length);
  portENTER_CRITICAL(&s_lock);
  if (s_queue && xQueueSend(s_queue, &packet, 0) != pdTRUE)
    atomic_fetch_add(&s_rx_dropped, 1);
  portEXIT_CRITICAL(&s_lock);
}
static void sent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  (void)info;
  atomic_store(&s_tx_ok, status == ESP_NOW_SEND_SUCCESS);
  atomic_store(&s_tx_pending, false);
}
static bool
send_packet(const uint8_t *destination, const uint8_t *bytes, size_t length, void *context) {
  (void)context;
  if (atomic_load(&s_tx_pending))
    return false;
  if (!(destination[0] & 1) && memcmp(s_peer, destination, 6)) {
    if (qm_node_mac_valid(s_peer) && esp_now_is_peer_exist(s_peer) &&
        esp_now_del_peer(s_peer) != ESP_OK)
      return false;
    memcpy(s_peer, destination, 6);
  }
  if (!esp_now_is_peer_exist(destination)) {
    esp_now_peer_info_t peer = {.channel = 6, .ifidx = WIFI_IF_STA, .encrypt = false};
    memcpy(peer.peer_addr, destination, 6);
    if (esp_now_add_peer(&peer) != ESP_OK)
      return false;
  }
  atomic_store(&s_tx_ok, false);
  atomic_store(&s_tx_pending, true);
  s_tx_started = millis();
  if (esp_now_send(destination, bytes, length) != ESP_OK) {
    atomic_store(&s_tx_pending, false);
    return false;
  }
  uint32_t started = millis();
  while (atomic_load(&s_tx_pending) && millis() - started < 100U)
    vTaskDelay(pdMS_TO_TICKS(1));
  return !atomic_load(&s_tx_pending) && atomic_load(&s_tx_ok);
}
static void worker(void *argument) {
  (void)argument;
  qm_node_t *node = heap_caps_calloc(1, sizeof(*node), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  wifi_ap_record_t *records =
      heap_caps_calloc(NODE_SCAN_RECORDS, sizeof(*records), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t *queue_bytes =
      heap_caps_malloc(NODE_QUEUE_DEPTH * sizeof(node_rx_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bool now_owned = false, driver_claimed = false;
  esp_err_t error = ESP_ERR_NO_MEM;
  if (!node || !records || !queue_bytes)
    goto cleanup;
  qm_node_init(node, s_view.kind, ((uint64_t)esp_random() << 32) | esp_random(), millis());
  QueueHandle_t queue =
      xQueueCreateStatic(NODE_QUEUE_DEPTH, sizeof(node_rx_t), queue_bytes, &s_queue_control);
  if (!queue)
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  s_queue = queue;
  portEXIT_CRITICAL(&s_lock);
  if (!service_esp_now_external_acquire()) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  driver_claimed = true;
  error = wifi_service_node_begin();
  if (error != ESP_OK)
    goto cleanup;
  error = esp_now_init();
  if (error != ESP_OK)
    goto cleanup;
  now_owned = true;
  error = esp_now_register_recv_cb(receive);
  if (error != ESP_OK)
    goto cleanup;
  error = esp_now_register_send_cb(sent);
  if (error != ESP_OK)
    goto cleanup;
  ESP_LOGI(TAG, "Passive wardrive node started");
  uint32_t next_scan = millis() + 500U;
  while (!atomic_load(&s_stop) && millis() - atomic_load(&s_poll) < NODE_P4_LEASE_MS) {
    if (atomic_load(&s_tx_pending) && millis() - s_tx_started > 1000U) {
      error = ESP_ERR_TIMEOUT;
      break;
    }
    node_rx_t packet;
    for (unsigned i = 0; i < NODE_QUEUE_DEPTH && xQueueReceive(queue, &packet, 0) == pdTRUE; i++)
      qm_node_receive(node, packet.source, packet.rssi, packet.data, packet.length, millis());
    unsigned pair = atomic_exchange(&s_pair, QM_NODE_CORES);
    if (pair < QM_NODE_CORES && !qm_node_pair(node, pair, millis()))
      snprintf(node->view.message, sizeof(node->view.message), "Core expired / search again");
    if (!atomic_load(&s_tx_pending))
      qm_node_tick(node, millis(), send_packet, NULL);
    if (!atomic_load(&s_tx_pending) && (int32_t)(millis() - next_scan) >= 0) {
      uint8_t channel = qm_node_next_channel(node);
      if (channel) {
        wifi_scan_config_t scan = {.channel = channel,
                                   .show_hidden = true,
                                   .scan_type = WIFI_SCAN_TYPE_PASSIVE,
                                   .scan_time.passive = node->dwell_ms};
        esp_err_t result = esp_wifi_scan_start(&scan, true);
        if (result == ESP_OK) {
          uint16_t count = NODE_SCAN_RECORDS;
          result = esp_wifi_scan_get_ap_records(&count, records);
          if (result == ESP_OK)
            for (unsigned i = 0; i < count; i++)
              qm_node_observe(node,
                              records[i].bssid,
                              (const char *)records[i].ssid,
                              records[i].primary,
                              records[i].rssi,
                              records[i].authmode);
        }
        if (result != ESP_OK)
          node->view.radio_errors++;
        esp_wifi_clear_ap_list();
        if (esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
          error = ESP_FAIL;
          break;
        }
        next_scan = millis() + (node->view.kind == QM_NODE_BISCUIT ? 650U : 350U);
      }
    }
    publish(node);
    vTaskDelay(pdMS_TO_TICKS(25));
  }
cleanup:
  portENTER_CRITICAL(&s_lock);
  s_view.state = QM_NODE_STOPPING;
  snprintf(s_view.message, sizeof(s_view.message), "Stopping node radio");
  portEXIT_CRITICAL(&s_lock);
  /* Retain ownership and allocated callback storage until the driver is stopped. */
  while (now_owned && esp_now_deinit() != ESP_OK)
    vTaskDelay(pdMS_TO_TICKS(250));
  while (wifi_service_node_end() != ESP_OK)
    vTaskDelay(pdMS_TO_TICKS(250));
  if (driver_claimed)
    service_esp_now_external_release();
  portENTER_CRITICAL(&s_lock);
  QueueHandle_t old = s_queue;
  s_queue = NULL;
  portEXIT_CRITICAL(&s_lock);
  if (old) {
    vQueueDelete(old);
  }
  free(queue_bytes);
  free(records);
  free(node);
  portENTER_CRITICAL(&s_lock);
  s_view.active = 0;
  s_view.state = error == ESP_OK ? QM_NODE_OFF : QM_NODE_ERROR;
  snprintf(s_view.message,
           sizeof(s_view.message),
           "%s",
           error == ESP_OK                  ? "Node stopped"
           : error == ESP_ERR_INVALID_STATE ? "Stop Wi-Fi / drive before node mode"
                                            : "Node radio could not start or recover");
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG, "Node stopped: %s", esp_err_to_name(error));
  atomic_store(&s_active, false);
  vTaskDeleteWithCaps(NULL);
}
spi_status_t quartermaster_node_radio_command(
    spi_id_t id, const uint8_t *p, uint8_t length, uint8_t *out, uint8_t *out_length) {
  if (id == SPI_ID_WIFI_QM_NODE_CONTROL) {
    if (length != 2 || p[0] > QM_NODE_PAIR || (p[0] == QM_NODE_STOP && p[1]))
      return SPI_STATUS_INVALID_ARG;
    if (p[0] == QM_NODE_START) {
      if (p[1] >= QM_NODE_KIND_COUNT)
        return SPI_STATUS_INVALID_ARG;
      if (atomic_exchange(&s_active, true))
        return SPI_STATUS_BUSY;
      atomic_store(&s_stop, false);
      atomic_store(&s_poll, millis());
      atomic_store(&s_pair, QM_NODE_CORES);
      atomic_store(&s_rx_dropped, 0);
      atomic_store(&s_tx_pending, false);
      atomic_store(&s_tx_ok, false);
      memset(s_peer, 0, sizeof(s_peer));
      portENTER_CRITICAL(&s_lock);
      memset(&s_view, 0, sizeof(s_view));
      s_view.version = 1;
      s_view.kind = p[1];
      s_view.active = 1;
      s_view.state = QM_NODE_SEARCHING;
      portEXIT_CRITICAL(&s_lock);
      if (xTaskCreatePinnedToCoreWithCaps(worker,
                                          "qm_node",
                                          NODE_STACK,
                                          NULL,
                                          SYS_PRIO_BACKGROUND,
                                          NULL,
                                          SYS_CORE_MAIN,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&s_active, false);
        return SPI_STATUS_ERROR;
      }
    } else if (p[0] == QM_NODE_STOP)
      atomic_store(&s_stop, true);
    else {
      if (p[1] >= QM_NODE_CORES || !atomic_load(&s_active))
        return SPI_STATUS_INVALID_ARG;
      atomic_store(&s_pair, p[1]);
    }
  } else if (id != SPI_ID_WIFI_QM_NODE_STATUS || length)
    return SPI_STATUS_INVALID_ARG;
  atomic_store(&s_poll, millis());
  portENTER_CRITICAL(&s_lock);
  s_view.version = 1;
  memcpy(out, &s_view, sizeof(s_view));
  portEXIT_CRITICAL(&s_lock);
  *out_length = sizeof(s_view);
  return SPI_STATUS_OK;
}
