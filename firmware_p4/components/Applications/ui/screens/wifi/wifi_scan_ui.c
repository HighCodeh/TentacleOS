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

#include "wifi_scan_ui.h"

#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "sys_prio.h"

#include "menu_component_ui.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "led_control.h"
#include "vfs_sdcard.h"
#include "storage_mkdir.h"
#include "storage_stream.h"
#include "tos_loot.h"
#include "tos_storage_paths.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "wifi_service.h"
#include "wifi_live_scan_ui.h"

static const char *TAG = "WIFI_SURVEY_UI";

#define SURVEY_MAX_APS       WIFI_LIVE_SCAN_MAX_APS
#define HISTORY_POINTS       20
#define TASK_STACK_SIZE      10240
#define SURVEY_DWELL_MIN     45
#define SURVEY_DWELL_MAX     90
#define SURVEY_FIELD_UNKNOWN UINT8_MAX

typedef struct {
  char ssid[33];
  uint8_t bssid[6];
  uint8_t channel;
  uint8_t second;
  int8_t rssi;
  int8_t rssi_min;
  int8_t rssi_max;
  int32_t rssi_sum;
  uint16_t samples;
  uint8_t authmode;
  uint8_t pairwise_cipher;
  uint8_t group_cipher;
  uint8_t bandwidth;
  uint8_t phy;
  uint8_t country[3];
} survey_ap_t;

EXT_RAM_BSS_ATTR static survey_ap_t s_aps[SURVEY_MAX_APS];
static int s_ap_count;
static uint32_t s_cycles;
static uint32_t s_elapsed_ms;
static uint16_t s_visible_2g;
static uint16_t s_visible_5g;
static atomic_bool s_saved;
static char s_json_path[256];
static char s_csv_path[256];

static atomic_bool s_worker_busy;
static uint32_t s_generation;

static const char *auth_name(uint8_t mode) {
  switch (mode) {
    case WIFI_AUTH_OPEN:
      return "OPEN";
    case WIFI_AUTH_WEP:
      return "WEP";
    case WIFI_AUTH_WPA_PSK:
      return "WPA";
    case WIFI_AUTH_WPA2_PSK:
      return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
      return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK:
      return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
      return "WPA2/WPA3";
    case WIFI_AUTH_WPA2_ENTERPRISE:
      return "WPA2-EAP";
    case WIFI_AUTH_WPA3_ENT_192:
      return "WPA3-EAP";
    case WIFI_AUTH_OWE:
      return "OWE";
    default:
      return "SECURED";
  }
}

static const char *cipher_name(uint8_t cipher) {
  switch (cipher) {
    case SURVEY_FIELD_UNKNOWN:
      return "unknown";
    case WIFI_CIPHER_TYPE_NONE:
      return "NONE";
    case WIFI_CIPHER_TYPE_WEP40:
    case WIFI_CIPHER_TYPE_WEP104:
      return "WEP";
    case WIFI_CIPHER_TYPE_TKIP:
      return "TKIP";
    case WIFI_CIPHER_TYPE_CCMP:
      return "CCMP";
    case WIFI_CIPHER_TYPE_TKIP_CCMP:
      return "TKIP+CCMP";
    case WIFI_CIPHER_TYPE_GCMP:
      return "GCMP";
    case WIFI_CIPHER_TYPE_GCMP256:
      return "GCMP256";
    default:
      return "OTHER";
  }
}

static int signal_quality(int8_t rssi) {
  int q = (rssi + 100) * 2;
  if (q < 0)
    q = 0;
  if (q > 100)
    q = 100;
  return q;
}

static const char *band_for_channel(uint8_t channel) {
  return channel >= 15 ? "5G" : "2.4G";
}

static int compare_rssi_desc(const void *a, const void *b) {
  const survey_ap_t *aa = (const survey_ap_t *)a;
  const survey_ap_t *bb = (const survey_ap_t *)b;
  return (int)bb->rssi - (int)aa->rssi;
}

static int find_bssid(const uint8_t bssid[6]) {
  for (int i = 0; i < s_ap_count; i++) {
    if (memcmp(s_aps[i].bssid, bssid, 6) == 0)
      return i;
  }
  return -1;
}

static void sanitize_ssid(char out[33], const uint8_t in[33]) {
  size_t i = 0;
  for (; i < 32 && in[i] != '\0'; i++) {
    uint8_t c = in[i];
    out[i] = (c >= 0x20 && c <= 0x7e) ? (char)c : '?';
  }
  out[i] = '\0';
  if (out[0] == '\0')
    strcpy(out, "[hidden]");
}

static void merge_record(const wifi_ap_record_t *rec) {
  int idx = find_bssid(rec->bssid);
  if (idx < 0) {
    if (s_ap_count < SURVEY_MAX_APS) {
      idx = s_ap_count++;
      memset(&s_aps[idx], 0, sizeof(s_aps[idx]));
      memcpy(s_aps[idx].bssid, rec->bssid, 6);
      s_aps[idx].rssi_min = rec->rssi;
      s_aps[idx].rssi_max = rec->rssi;
    } else {
      int weakest = s_ap_count - 1;
      if (rec->rssi <= s_aps[weakest].rssi)
        return;
      idx = weakest;
      memset(&s_aps[idx], 0, sizeof(s_aps[idx]));
      memcpy(s_aps[idx].bssid, rec->bssid, 6);
      s_aps[idx].rssi_min = rec->rssi;
      s_aps[idx].rssi_max = rec->rssi;
    }
  }

  survey_ap_t *ap = &s_aps[idx];
  sanitize_ssid(ap->ssid, rec->ssid);
  ap->channel = rec->primary;
  ap->second = (uint8_t)rec->second;
  ap->rssi = rec->rssi;
  if (rec->rssi < ap->rssi_min)
    ap->rssi_min = rec->rssi;
  if (rec->rssi > ap->rssi_max)
    ap->rssi_max = rec->rssi;
  ap->rssi_sum += rec->rssi;
  if (ap->samples < UINT16_MAX)
    ap->samples++;
  ap->authmode = (uint8_t)rec->authmode;
  ap->pairwise_cipher = (uint8_t)rec->pairwise_cipher;
  ap->group_cipher = (uint8_t)rec->group_cipher;
  ap->bandwidth = SURVEY_FIELD_UNKNOWN;
  ap->phy = (uint8_t)((rec->phy_11a ? 0x01 : 0) | (rec->phy_11b ? 0x02 : 0) |
                      (rec->phy_11g ? 0x04 : 0) | (rec->phy_11n ? 0x08 : 0) |
                      (rec->phy_11ac ? 0x10 : 0) | (rec->phy_11ax ? 0x20 : 0));
  memcpy(ap->country, rec->country.cc, sizeof(ap->country));
}

static bool write_text(storage_stream_t stream, const char *text) {
  return stream != NULL && text != NULL &&
         storage_stream_write(stream, text, strlen(text)) == ESP_OK;
}

static void json_escape(const char *src, char *dst, size_t dst_size) {
  size_t o = 0;
  for (size_t i = 0; src[i] != '\0' && o + 2 < dst_size; i++) {
    char c = src[i];
    if (c == '"' || c == '\\')
      dst[o++] = '\\';
    dst[o++] = c;
  }
  dst[o] = '\0';
}

static bool save_survey(void) {
  s_saved = false;
  s_json_path[0] = '\0';
  s_csv_path[0] = '\0';
  if (!vfs_sdcard_is_mounted() || s_ap_count == 0)
    return false;
  if (storage_mkdir_recursive(TOS_PATH_WIFI_LOOT_SURVEYS) != ESP_OK)
    return false;

  tos_loot_generate_path(
      TOS_PATH_WIFI_LOOT_SURVEYS, "survey", "json", s_json_path, sizeof(s_json_path), NULL, 0);
  strncpy(s_csv_path, s_json_path, sizeof(s_csv_path) - 1);
  s_csv_path[sizeof(s_csv_path) - 1] = '\0';
  char *dot = strrchr(s_csv_path, '.');
  if (dot != NULL)
    strcpy(dot, ".csv");

  storage_stream_t json = storage_stream_open(s_json_path, "wb");
  storage_stream_t csv = storage_stream_open(s_csv_path, "wb");
  if (json == NULL || csv == NULL) {
    if (json != NULL)
      storage_stream_close(json);
    if (csv != NULL)
      storage_stream_close(csv);
    return false;
  }

  bool ok = true;
  char line[384];
  snprintf(line,
           sizeof(line),
           "{\"mode\":\"%s\",\"band\":\"%s\",\"cycles\":%lu,\"elapsed_ms\":%lu,"
           "\"access_points\":[\n",
           "Continuous",
           "Dual",
           (unsigned long)s_cycles,
           (unsigned long)s_elapsed_ms);
  ok &= write_text(json, line);
  ok &= write_text(csv,
                   "ssid,bssid,band,channel,rssi_last,rssi_min,rssi_max,rssi_avg,quality,auth,"
                   "pairwise,group,samples,country\n");

  for (int i = 0; i < s_ap_count; i++) {
    const survey_ap_t *ap = &s_aps[i];
    char escaped[70];
    json_escape(ap->ssid, escaped, sizeof(escaped));
    int avg = ap->samples ? (int)(ap->rssi_sum / ap->samples) : ap->rssi;
    snprintf(line,
             sizeof(line),
             "%s{\"ssid\":\"%s\",\"bssid\":\"%02X:%02X:%02X:%02X:%02X:%02X\","
             "\"band\":\"%s\",\"channel\":%u,\"rssi\":%d,\"rssi_min\":%d,"
             "\"rssi_max\":%d,\"rssi_avg\":%d,\"quality\":%d,\"auth\":\"%s\","
             "\"pairwise\":\"%s\",\"group\":\"%s\",\"samples\":%u,"
             "\"country\":\"%c%c\"}",
             i ? ",\n" : "",
             escaped,
             ap->bssid[0],
             ap->bssid[1],
             ap->bssid[2],
             ap->bssid[3],
             ap->bssid[4],
             ap->bssid[5],
             band_for_channel(ap->channel),
             ap->channel,
             ap->rssi,
             ap->rssi_min,
             ap->rssi_max,
             avg,
             signal_quality(ap->rssi),
             auth_name(ap->authmode),
             cipher_name(ap->pairwise_cipher),
             cipher_name(ap->group_cipher),
             ap->samples,
             ap->country[0] ? ap->country[0] : '-',
             ap->country[1] ? ap->country[1] : '-');
    ok &= write_text(json, line);

    // SSIDs are printable ASCII after sanitization. Replace commas to keep the
    // CSV directly importable without a heavyweight quoting path.
    char csv_ssid[33];
    strncpy(csv_ssid, ap->ssid, sizeof(csv_ssid));
    csv_ssid[sizeof(csv_ssid) - 1] = '\0';
    for (size_t j = 0; csv_ssid[j] != '\0'; j++) {
      if (csv_ssid[j] == ',')
        csv_ssid[j] = ';';
    }
    snprintf(line,
             sizeof(line),
             "%s,%02X:%02X:%02X:%02X:%02X:%02X,%s,%u,%d,%d,%d,%d,%d,%s,%s,%s,%u,%c%c\n",
             csv_ssid,
             ap->bssid[0],
             ap->bssid[1],
             ap->bssid[2],
             ap->bssid[3],
             ap->bssid[4],
             ap->bssid[5],
             band_for_channel(ap->channel),
             ap->channel,
             ap->rssi,
             ap->rssi_min,
             ap->rssi_max,
             avg,
             signal_quality(ap->rssi),
             auth_name(ap->authmode),
             cipher_name(ap->pairwise_cipher),
             cipher_name(ap->group_cipher),
             ap->samples,
             ap->country[0] ? ap->country[0] : '-',
             ap->country[1] ? ap->country[1] : '-');
    ok &= write_text(csv, line);
  }
  ok &= write_text(json, "\n]}\n");
  ok &= storage_stream_flush(json) == ESP_OK;
  ok &= storage_stream_flush(csv) == ESP_OK;
  esp_err_t json_close = storage_stream_close(json);
  esp_err_t csv_close = storage_stream_close(csv);
  ok &= json_close == ESP_OK && csv_close == ESP_OK;
  s_saved = ok;
  return ok;
}

static void finish_survey_cb(void *unused) {
  uint32_t generation = (uint32_t)(uintptr_t)unused;
  if (generation != s_generation)
    return;
  notify(s_saved ? NOTIFY_SAVED : NOTIFY_WARNING,
         s_saved ? "Survey saved to microSD" : "Survey export unavailable");
}

static void survey_save_worker(void *arg) {
  if (save_survey()) {
    ESP_LOGI(TAG, "Survey saved to microSD");
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "Survey export unavailable");
    led_signal_warning();
  }
  s_worker_busy = false;
  ui_async_call(finish_survey_cb, arg);
  vTaskDelete(NULL);
}

static void survey_collected(void *arg) {
  wifi_live_scan_status_t status;
  wifi_live_scan_get_status(&status);
  for (uint16_t i = 0; i < status.count; i++) {
    wifi_ap_record_t record;
    if (wifi_live_scan_get_record(i, &record) == ESP_OK) {
      merge_record(&record);
      wifi_live_scan_observation_t stats;
      int index = find_bssid(record.bssid);
      if (index >= 0 && wifi_live_scan_get_observation(i, &stats) == ESP_OK) {
        s_aps[index].rssi_min = stats.rssi_min;
        s_aps[index].rssi_max = stats.rssi_max;
        s_aps[index].rssi_sum = stats.rssi_sum;
        s_aps[index].samples = stats.samples;
      }
      if (record.primary >= 15)
        s_visible_5g++;
      else
        s_visible_2g++;
    }
  }
  s_elapsed_ms = lv_tick_elaps(s_elapsed_ms);
  s_cycles = status.sweeps;
  qsort(s_aps, s_ap_count, sizeof(s_aps[0]), compare_rssi_desc);
  ui_switch_screen(SCREEN_WIFI_MENU);
  notify(NOTIFY_INFO, "Saving survey to microSD...");
  s_worker_busy = true;
  if (xTaskCreatePinnedToCore(survey_save_worker,
                              "survey_save",
                              TASK_STACK_SIZE,
                              arg,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    s_worker_busy = false;
    ESP_LOGE(TAG, "Could not create survey export worker");
    led_signal_error();
    finish_survey_cb(arg);
  }
}

static void open_failed(void *message) {
  ui_switch_screen(SCREEN_WIFI_MENU);
  msgbox_open(LV_SYMBOL_WIFI, (const char *)message, "OK", NULL, NULL);
}

static void start_survey(void) {
  if (s_worker_busy)
    return;
  memset(s_aps, 0, sizeof(s_aps));
  s_ap_count = 0;
  s_cycles = 0;
  s_elapsed_ms = 0;
  s_visible_2g = 0;
  s_visible_5g = 0;
  s_saved = false;
  s_generation++;
  s_elapsed_ms = lv_tick_get();
  if (wifi_live_scan_ui_open(
          SPI_WIFI_BAND_DUAL, survey_collected, (void *)(uintptr_t)s_generation) != ESP_OK) {
    ESP_LOGE(TAG, "Could not start live survey");
    s_worker_busy = false;
    led_signal_error();
    ui_async_call(open_failed, "Could not start live scan. Try again.");
  } else {
    wifi_live_scan_ui_keep_results(true);
  }
}

void ui_wifi_scan_open(void) {
  if (s_worker_busy) {
    ui_async_call(open_failed, "Finishing survey export. Try again.");
    return;
  }
  start_survey();
}
