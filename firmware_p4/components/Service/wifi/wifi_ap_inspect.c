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

#include "wifi_ap_inspect.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_control.h"
#include "storage_mkdir.h"
#include "storage_stream.h"
#include "sys_prio.h"
#include "tos_storage_paths.h"
#include "vfs_sdcard.h"
#include "wifi_sniffer.h"

#define INSPECT_STACK_BYTES  8192
#define INSPECT_WAIT_MS      50
#define INSPECT_POLL_MS      500
#define INSPECT_DRAIN_US     7000000
#define INSPECT_US_PER_MS    1000
#define INSPECT_HEADER_SIZE  24
#define INSPECT_ADDR1        4
#define INSPECT_ADDR2        10
#define INSPECT_ADDR3        16
#define INSPECT_TYPE_MASK    0x0C
#define INSPECT_DATA         0x08
#define INSPECT_DS_MASK      0x03
#define INSPECT_TO_DS        0x01
#define INSPECT_FROM_DS      0x02
#define INSPECT_NAME_ESCAPED 193
#define INSPECT_JSON_SIZE    1024
#define INSPECT_DIR          TOS_PATH_WIFI "/loot/networks"

static const char *TAG = "WIFI_AP_INSPECT";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static wifi_ap_inspect_snapshot_t s_snapshot;
// Separate trackers keep the general dashboard's all-AP-frame statistics intact.
// Bulk sample storage is in PSRAM; callbacks only append, never sort or draw.
EXT_RAM_BSS_ATTR static wifi_signal_tracker_t s_trackers[WIFI_AP_INSPECT_CLIENTS + 1];
static atomic_bool s_busy, s_stop, s_accept_frames;
static bool s_save;

static uint32_t millis(void) {
  return (uint32_t)(esp_timer_get_time() / INSPECT_US_PER_MS);
}

static bool same_mac(const uint8_t *a, const uint8_t *b) {
  return memcmp(a, b, WIFI_AP_INSPECT_MAC_SIZE) == 0;
}

static void record_observation(wifi_live_scan_observation_t *signal, int8_t rssi, uint32_t now) {
  if (signal->samples == 0) {
    signal->first_seen_ms = now;
    signal->rssi_min = signal->rssi_max = rssi;
  }
  if (rssi < signal->rssi_min)
    signal->rssi_min = rssi;
  if (rssi > signal->rssi_max)
    signal->rssi_max = rssi;
  if (signal->samples < UINT16_MAX) {
    signal->samples++;
    signal->rssi_sum += rssi;
  }
  signal->last_seen_ms = now;
  signal->recent_rssi[signal->history_head] = rssi;
  signal->history_head = (signal->history_head + 1) % WIFI_LIVE_SCAN_HISTORY_COUNT;
  if (signal->history_count < WIFI_LIVE_SCAN_HISTORY_COUNT)
    signal->history_count++;
}

static void record_signal(int8_t rssi, uint32_t now) {
  record_observation(&s_snapshot.signal, rssi, now);
  s_snapshot.ap.rssi = rssi;
  s_snapshot.has_signal = true;
}

static void record_client(const uint8_t *mac, int8_t rssi, bool transmitted, uint32_t now) {
  static const uint8_t ZERO[WIFI_AP_INSPECT_MAC_SIZE] = {0};
  if ((mac[0] & 1) || same_mac(mac, ZERO) || same_mac(mac, s_snapshot.ap.bssid))
    return;
  uint16_t at = 0;
  while (at < s_snapshot.client_count && !same_mac(mac, s_snapshot.clients[at].mac))
    at++;
  if (at == WIFI_AP_INSPECT_CLIENTS)
    return;
  if (at == s_snapshot.client_count) {
    s_snapshot.client_count++;
    memcpy(s_snapshot.clients[at].mac, mac, WIFI_AP_INSPECT_MAC_SIZE);
  }
  wifi_ap_inspect_client_t *client = &s_snapshot.clients[at];
  client->frames++;
  client->last_seen_ms = now;
  // A downlink's RSSI belongs to the AP, not to the addressed client.
  if (transmitted) {
    record_observation(&client->signal, rssi, now);
    wifi_signal_tracker_push(&s_trackers[at + 1], rssi, now);
    client->rssi = rssi;
    client->has_rssi = true;
  }
}

static void on_frame(const uint8_t *frame, uint16_t len, int8_t rssi, uint8_t channel) {
  if (frame == NULL || len < INSPECT_HEADER_SIZE || (frame[0] & 3) != 0 ||
      !atomic_load(&s_accept_frames))
    return;
  uint8_t type = frame[0] & INSPECT_TYPE_MASK;
  uint8_t ds = frame[1] & INSPECT_DS_MASK;
  uint32_t now = millis();
  portENTER_CRITICAL(&s_lock);
  if (!atomic_load(&s_accept_frames) || channel != s_snapshot.ap.primary)
    goto done;
  const uint8_t *bssid = s_snapshot.ap.bssid;
  if (type == 0 && ds == 0 && same_mac(frame + INSPECT_ADDR3, bssid)) {
    s_snapshot.frames++;
    if (same_mac(frame + INSPECT_ADDR2, bssid)) {
      record_signal(rssi, now);
      // Beacon (8) / probe response (5) powers are more comparable than data TX.
      uint8_t subtype = frame[0] & 0xF0;
      if (subtype == 0x80 || subtype == 0x50)
        wifi_signal_tracker_push(&s_trackers[0], rssi, now);
    }
  } else if (type == INSPECT_DATA && ds == INSPECT_TO_DS &&
             same_mac(frame + INSPECT_ADDR1, bssid)) {
    s_snapshot.frames++;
    record_client(frame + INSPECT_ADDR2, rssi, true, now);
  } else if (type == INSPECT_DATA && ds == INSPECT_FROM_DS &&
             same_mac(frame + INSPECT_ADDR2, bssid)) {
    s_snapshot.frames++;
    record_signal(rssi, now);
    record_client(frame + INSPECT_ADDR1, rssi, false, now);
  }
done:
  portEXIT_CRITICAL(&s_lock);
}

static void escape_name(const uint8_t *src, char *dst) {
  size_t at = 0;
  for (size_t i = 0; i < sizeof(s_snapshot.ap.ssid) - 1 && src[i]; i++) {
    unsigned char c = src[i];
    if (c == '"' || c == '\\') {
      dst[at++] = '\\';
      dst[at++] = c;
    } else if (c < 0x20 || c >= 0x7F)
      at += (size_t)snprintf(dst + at, 7, "\\u%04x", c);
    else
      dst[at++] = c;
  }
  dst[at] = '\0';
}

static esp_err_t save_network(void) {
  if (!vfs_sdcard_is_mounted())
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = storage_mkdir_recursive(INSPECT_DIR);
  if (error != ESP_OK)
    return error;
  wifi_ap_record_t *ap = &s_snapshot.ap;
  wifi_live_scan_observation_t *signal = &s_snapshot.signal;
  char path[WIFI_AP_INSPECT_PATH_SIZE], escaped[INSPECT_NAME_ESCAPED], json[INSPECT_JSON_SIZE];
  escape_name(ap->ssid, escaped);
  int n = snprintf(path,
                   sizeof(path),
                   INSPECT_DIR "/ap_%02X%02X%02X%02X%02X%02X_%llu.json",
                   ap->bssid[0],
                   ap->bssid[1],
                   ap->bssid[2],
                   ap->bssid[3],
                   ap->bssid[4],
                   ap->bssid[5],
                   (unsigned long long)esp_timer_get_time());
  if (n < 0 || (size_t)n >= sizeof(path))
    return ESP_ERR_INVALID_SIZE;
  n = snprintf(json,
               sizeof(json),
               "{\"ssid\":\"%s\",\"bssid\":\"%02X:%02X:%02X:%02X:%02X:%02X\","
               "\"channel\":%u,\"authmode\":%u,\"rssi\":%d,\"rssi_min\":%d,"
               "\"rssi_max\":%d,\"samples\":%u}\n",
               escaped,
               ap->bssid[0],
               ap->bssid[1],
               ap->bssid[2],
               ap->bssid[3],
               ap->bssid[4],
               ap->bssid[5],
               ap->primary,
               ap->authmode,
               ap->rssi,
               signal->rssi_min,
               signal->rssi_max,
               signal->samples);
  if (n < 0 || (size_t)n >= sizeof(json))
    return ESP_ERR_INVALID_SIZE;
  storage_stream_t stream = storage_stream_open(path, "wb");
  if (stream == NULL)
    return ESP_FAIL;
  error = storage_stream_write(stream, json, (size_t)n);
  esp_err_t flush_error = storage_stream_flush(stream);
  esp_err_t close_error = storage_stream_close(stream);
  if (error == ESP_OK)
    error = flush_error;
  if (error == ESP_OK)
    error = close_error;
  if (error == ESP_OK) {
    portENTER_CRITICAL(&s_lock);
    snprintf(s_snapshot.path, sizeof(s_snapshot.path), "%s", path);
    s_snapshot.is_saved = true;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "Saved selected AP: %s", path);
    led_signal_info();
  } else
    remove(path);
  return error;
}

static void worker(void *unused) {
  (void)unused;
  esp_err_t error = ESP_OK;
  bool started = false;
  if (s_save) {
    error = save_network();
    goto cleanup;
  }
  int64_t deadline = esp_timer_get_time() + INSPECT_DRAIN_US;
  wifi_live_scan_status_t scan;
  do {
    wifi_live_scan_get_status(&scan);
    if (!scan.is_running)
      break;
    if (atomic_load(&s_stop))
      goto cleanup;
    if (esp_timer_get_time() >= deadline) {
      error = ESP_ERR_TIMEOUT;
      goto cleanup;
    }
    vTaskDelay(pdMS_TO_TICKS(INSPECT_WAIT_MS));
  } while (true);
  if (atomic_load(&s_stop))
    goto cleanup;
  atomic_store(&s_accept_frames, true);
  started = wifi_sniffer_start_observer(s_snapshot.ap.primary, on_frame);
  if (!started) {
    error = ESP_FAIL;
    goto cleanup;
  }
  portENTER_CRITICAL(&s_lock);
  s_snapshot.is_monitoring = true;
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG, "Observing selected AP on channel %u", s_snapshot.ap.primary);
  while (!atomic_load(&s_stop)) {
    wifi_sniffer_stats_t stats;
    if (!wifi_sniffer_get_stats(&stats)) {
      error = ESP_FAIL;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(INSPECT_POLL_MS));
  }
cleanup:
  atomic_store(&s_accept_frames, false);
  if (started) {
    wifi_sniffer_stop();
    ESP_LOGI(TAG,
             "Observer stopped: frames=%lu clients=%u AP_seen=%d RSSI=%d",
             (unsigned long)s_snapshot.frames,
             s_snapshot.client_count,
             s_snapshot.has_signal,
             s_snapshot.ap.rssi);
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "AP operation failed: %s", esp_err_to_name(error));
    led_signal_error();
  }
  portENTER_CRITICAL(&s_lock);
  s_snapshot.error = error;
  s_snapshot.is_monitoring = false;
  portEXIT_CRITICAL(&s_lock);
  atomic_store(&s_busy, false);
  vTaskDelete(NULL);
}

static esp_err_t start(const wifi_ap_record_t *ap, const wifi_live_scan_observation_t *signal) {
  if (ap == NULL || ap->primary == 0)
    return ESP_ERR_INVALID_ARG;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_busy, &expected, true))
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_lock);
  // Invalidate ring indexes only: old storage is unreachable, so there is no
  // bulk PSRAM clearing inside the critical section or race with readers.
  for (uint16_t i = 0; i <= WIFI_AP_INSPECT_CLIENTS; ++i) {
    s_trackers[i].count = 0;
    s_trackers[i].head = 0;
  }
  s_snapshot = (wifi_ap_inspect_snapshot_t){.ap = *ap};
  if (signal != NULL)
    s_snapshot.signal = *signal;
  portEXIT_CRITICAL(&s_lock);
  s_save = signal != NULL;
  atomic_store(&s_stop, false);
  atomic_store(&s_accept_frames, false);
  if (xTaskCreatePinnedToCore(worker,
                              "ap_inspect",
                              INSPECT_STACK_BYTES,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) == pdPASS)
    return ESP_OK;
  portENTER_CRITICAL(&s_lock);
  s_snapshot.error = ESP_ERR_NO_MEM;
  portEXIT_CRITICAL(&s_lock);
  atomic_store(&s_busy, false);
  ESP_LOGE(TAG, "Cannot allocate AP worker");
  led_signal_error();
  return ESP_ERR_NO_MEM;
}

esp_err_t wifi_ap_inspect_start(const wifi_ap_record_t *ap) {
  return start(ap, NULL);
}
esp_err_t wifi_ap_inspect_save(const wifi_ap_record_t *ap,
                               const wifi_live_scan_observation_t *signal) {
  if (signal == NULL)
    return ESP_ERR_INVALID_ARG;
  return start(ap, signal);
}
void wifi_ap_inspect_stop(void) {
  atomic_store(&s_stop, true);
  atomic_store(&s_accept_frames, false);
}
bool wifi_ap_inspect_is_busy(void) {
  return atomic_load(&s_busy);
}
void wifi_ap_inspect_snapshot(wifi_ap_inspect_snapshot_t *out_snapshot) {
  if (out_snapshot == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_snapshot = s_snapshot;
  out_snapshot->is_busy = atomic_load(&s_busy);
  portEXIT_CRITICAL(&s_lock);
}

bool wifi_ap_inspect_signal_read(const uint8_t mac[WIFI_AP_INSPECT_MAC_SIZE],
                                 wifi_signal_reading_t *out) {
  if (out == NULL)
    return false;
  *out = (wifi_signal_reading_t){0};
  if (mac == NULL)
    return false;
  wifi_signal_tracker_t samples;
  bool found = false;
  portENTER_CRITICAL(&s_lock);
  if (same_mac(mac, s_snapshot.ap.bssid)) {
    samples = s_trackers[0];
    found = true;
  } else {
    for (uint16_t i = 0; i < s_snapshot.client_count; ++i) {
      if (same_mac(mac, s_snapshot.clients[i].mac)) {
        samples = s_trackers[i + 1];
        found = true;
        break;
      }
    }
  }
  portEXIT_CRITICAL(&s_lock);
  if (!found)
    return false;
  wifi_signal_tracker_read(&samples, millis(), out);
  return out->valid;
}
