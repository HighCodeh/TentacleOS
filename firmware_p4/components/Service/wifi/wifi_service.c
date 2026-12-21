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

#include "wifi_service.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bluetooth_service.h"
#include "connection_settings.h"
#include "spi_bridge.h"
#include "sys_prio.h"
#include "led_control.h"

static const char *TAG = "WIFI_SERVICE_P4";

#define SSID_MAX_LEN            33
#define STATUS_POLL_MS          1000
#define REGION_QUERY_TIMEOUT_MS 1500U
#define REGION_LAST_2G_CHANNEL  14U
#define REGION_CHANNEL_MASK     0x1ffffffeU

static wifi_ap_record_t s_cached_record;
static char s_connected_ssid[SSID_MAX_LEN] = {0};

// Cached Wi-Fi status. The header polls is_active/is_connected from an lv_timer
// on the LVGL thread; doing a blocking SPI RPC there froze the renderer whenever
// the bridge was busy (e.g. during a scan, which holds the bridge mutex for
// seconds). A background task refreshes this cache off the UI thread, and the
// getters just read it, so the UI never blocks on the bridge.
static TaskHandle_t s_status_task = NULL;

static esp_err_t region_command(spi_id_t command, const char *code, wifi_region_state_t *out_state);

static void status_poll_task(void *arg) {
  (void)arg;
  while (1) {
    (void)connection_settings_refresh_radios();
    (void)connection_settings_refresh_region();
    vTaskDelay(pdMS_TO_TICKS(STATUS_POLL_MS));
  }
}

void wifi_service_init(void) {
  if (s_status_task == NULL) {
    if (xTaskCreatePinnedToCore(status_poll_task,
                                "wifi_status",
                                4096,
                                NULL,
                                SYS_PRIO_BACKGROUND,
                                &s_status_task,
                                SYS_CORE_RADIO) != pdPASS) {
      ESP_LOGE(TAG, "Cannot start radio status poller");
      led_signal_error();
    }
  }
}

void wifi_service_deinit(void) {
  spi_bridge_send_command(
      SPI_ID_WIFI_STOP, NULL, 0, NULL, NULL, 0, spi_bridge_get_timeout(SPI_ID_WIFI_STOP));
}

void wifi_service_start(void) {
  spi_bridge_send_command(
      SPI_ID_WIFI_START, NULL, 0, NULL, NULL, 0, spi_bridge_get_timeout(SPI_ID_WIFI_START));
}

void wifi_service_stop(void) {
  spi_bridge_send_command(
      SPI_ID_WIFI_STOP, NULL, 0, NULL, NULL, 0, spi_bridge_get_timeout(SPI_ID_WIFI_STOP));
}

esp_err_t wifi_service_scan(void) {
  // The C5 runs the scan; the helper polls the status without holding the bridge
  // (so the UI and other peripherals stay free) and returns once it completes.
  return spi_bridge_run_scan(SPI_ID_WIFI_SCAN, SPI_ID_WIFI_SCAN_STATUS, NULL, 0);
}

esp_err_t
wifi_service_scan_ex(uint8_t band, bool passive, uint16_t dwell_min_ms, uint16_t dwell_max_ms) {
  if (band > SPI_WIFI_BAND_5G)
    return ESP_ERR_INVALID_ARG;
  spi_wifi_scan_config_t cfg = {
      .band = band,
      .passive = passive ? 1 : 0,
      .dwell_min_ms = dwell_min_ms,
      .dwell_max_ms = dwell_max_ms,
  };
  return spi_bridge_run_scan(
      SPI_ID_WIFI_SCAN, SPI_ID_WIFI_SCAN_STATUS, (const uint8_t *)&cfg, sizeof(cfg));
}

uint16_t wifi_service_get_ap_count(void) {
  spi_header_t resp;
  uint8_t payload[2];
  uint16_t magic_count = SPI_DATA_INDEX_COUNT;

  if (spi_bridge_send_command(SPI_ID_SYSTEM_DATA,
                              (uint8_t *)&magic_count,
                              2,
                              &resp,
                              payload,
                              sizeof(payload),
                              spi_bridge_get_timeout(SPI_ID_SYSTEM_DATA)) == ESP_OK) {
    uint16_t count;
    memcpy(&count, payload, 2);
    return count;
  }
  return 0;
}

wifi_ap_record_t *wifi_service_get_ap_record(uint16_t index) {
  spi_header_t resp;

  if (spi_bridge_send_command(SPI_ID_SYSTEM_DATA,
                              (uint8_t *)&index,
                              2,
                              &resp,
                              (uint8_t *)&s_cached_record,
                              sizeof(s_cached_record),
                              spi_bridge_get_timeout(SPI_ID_SYSTEM_DATA)) == ESP_OK) {
    // SSIDs are arbitrary bytes off the air. Non-printable / invalid-UTF-8 bytes
    // hang LVGL's text renderer (the font only has ASCII glyphs anyway), so
    // replace anything outside printable ASCII with '?'. Single point, so every
    // consumer (console + UI) gets clean text.
    for (size_t i = 0; i < sizeof(s_cached_record.ssid) && s_cached_record.ssid[i] != '\0'; i++) {
      uint8_t c = s_cached_record.ssid[i];
      if (c < 0x20 || c > 0x7E) {
        s_cached_record.ssid[i] = '?';
      }
    }
    // Hidden networks come back with an empty SSID: show a placeholder instead
    // of a blank row. Single point, so every consumer (console + UI) gets it.
    if (s_cached_record.ssid[0] == '\0') {
      strcpy((char *)s_cached_record.ssid, "[rede oculta]");
    }
    return &s_cached_record;
  }
  return NULL;
}

esp_err_t wifi_service_connect_to_ap(const char *ssid, const char *password) {
  spi_wifi_connect_t cfg = {0};
  if (ssid == NULL || ssid[0] == '\0' || strnlen(ssid, sizeof(cfg.ssid) + 1) > sizeof(cfg.ssid) ||
      (password != NULL && strnlen(password, sizeof(cfg.password) + 1) > sizeof(cfg.password)))
    return ESP_ERR_INVALID_ARG;

  memcpy(cfg.ssid, ssid, strlen(ssid));
  if (password != NULL)
    memcpy(cfg.password, password, strlen(password));
  return spi_bridge_send_command(SPI_ID_WIFI_CONNECT,
                                 (uint8_t *)&cfg,
                                 password == NULL ? sizeof(cfg.ssid) : sizeof(cfg),
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_CONNECT));
}

bool wifi_service_is_connected(void) {
  connection_settings_radio_state_t state;
  connection_settings_get_radios(&state);
  return state.is_known && state.wifi_connected;
}

const char *wifi_service_get_connected_ssid(void) {
  spi_header_t resp;

  if (spi_bridge_send_command(SPI_ID_WIFI_GET_STA_INFO,
                              NULL,
                              0,
                              &resp,
                              (uint8_t *)s_connected_ssid,
                              sizeof(s_connected_ssid),
                              spi_bridge_get_timeout(SPI_ID_WIFI_GET_STA_INFO)) == ESP_OK) {
    s_connected_ssid[SSID_MAX_LEN - 1] = '\0';
    return s_connected_ssid;
  }
  return NULL;
}

bool wifi_service_is_active(void) {
  connection_settings_radio_state_t state;
  connection_settings_get_radios(&state);
  return state.is_known && state.wifi_on;
}

esp_err_t wifi_service_get_ip(uint8_t interface, uint8_t out_ip[4]) {
  if (out_ip == NULL || interface > 1)
    return ESP_ERR_INVALID_ARG;

  spi_header_t resp;
  spi_wifi_ip_info_t info = {0};
  esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_GET_IP_INFO,
                                          &interface,
                                          1,
                                          &resp,
                                          (uint8_t *)&info,
                                          sizeof(info),
                                          spi_bridge_get_timeout(SPI_ID_WIFI_GET_IP_INFO));
  if (err != ESP_OK)
    return err;
  out_ip[0] = (uint8_t)(info.ip & 0xFF);
  out_ip[1] = (uint8_t)((info.ip >> 8) & 0xFF);
  out_ip[2] = (uint8_t)((info.ip >> 16) & 0xFF);
  out_ip[3] = (uint8_t)((info.ip >> 24) & 0xFF);
  return ESP_OK;
}

void wifi_service_change_to_hotspot(const char *new_ssid) {
  wifi_service_set_ap_ssid(new_ssid);
}

esp_err_t wifi_service_get_region(wifi_region_state_t *out_state) {
  return region_command(SPI_ID_WIFI_REGION_GET, NULL, out_state);
}

esp_err_t wifi_service_set_region(const char *code, wifi_region_state_t *out_state) {
  if (code == NULL)
    return ESP_ERR_INVALID_ARG;
  return region_command(SPI_ID_WIFI_REGION_SET, code, out_state);
}

esp_err_t wifi_service_save_ap_config(
    const char *ssid, const char *password, uint8_t max_conn, const char *ip_addr, bool enabled) {
  spi_wifi_ap_config_t cfg = {0};

  if (ssid == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  strncpy(cfg.ssid, ssid, sizeof(cfg.ssid));
  if (password != NULL) {
    strncpy(cfg.password, password, sizeof(cfg.password));
  }
  cfg.max_conn = max_conn;
  if (ip_addr != NULL) {
    strncpy(cfg.ip_addr, ip_addr, sizeof(cfg.ip_addr));
  }
  cfg.enabled = enabled ? 1 : 0;

  return spi_bridge_send_command(SPI_ID_WIFI_SAVE_AP_CONFIG,
                                 (uint8_t *)&cfg,
                                 sizeof(cfg),
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_SAVE_AP_CONFIG));
}

esp_err_t wifi_service_set_enabled(bool enabled) {
  uint8_t payload = enabled ? 1 : 0;
  return spi_bridge_send_command(SPI_ID_WIFI_SET_ENABLED,
                                 &payload,
                                 1,
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_SET_ENABLED));
}

esp_err_t wifi_service_set_ap_ssid(const char *ssid) {
  return spi_bridge_send_command(SPI_ID_WIFI_SET_AP,
                                 (uint8_t *)ssid,
                                 strlen(ssid),
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_SET_AP));
}

esp_err_t wifi_service_set_ap_password(const char *password) {
  if (password == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  return spi_bridge_send_command(SPI_ID_WIFI_SET_AP_PASSWORD,
                                 (uint8_t *)password,
                                 strlen(password),
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_SET_AP_PASSWORD));
}

esp_err_t wifi_service_set_ap_max_conn(uint8_t max_conn) {
  uint8_t payload = max_conn;
  return spi_bridge_send_command(SPI_ID_WIFI_SET_AP_MAX_CONN,
                                 &payload,
                                 1,
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_SET_AP_MAX_CONN));
}

esp_err_t wifi_service_set_ap_ip(const char *ip_addr) {
  if (ip_addr == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  return spi_bridge_send_command(SPI_ID_WIFI_SET_AP_IP,
                                 (uint8_t *)ip_addr,
                                 strlen(ip_addr),
                                 NULL,
                                 NULL,
                                 0,
                                 spi_bridge_get_timeout(SPI_ID_WIFI_SET_AP_IP));
}

void wifi_service_promiscuous_start(wifi_promiscuous_cb_t cb, wifi_promiscuous_filter_t *filter) {
  (void)cb;
  (void)filter;
  esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_PROMISC_START,
                                          NULL,
                                          0,
                                          NULL,
                                          NULL,
                                          0,
                                          spi_bridge_get_timeout(SPI_ID_WIFI_PROMISC_START));
  if (err == ESP_ERR_NOT_SUPPORTED) {
    ESP_LOGW(TAG, "Promiscuous start not supported over SPI");
  }
}

void wifi_service_promiscuous_stop(void) {
  esp_err_t err = spi_bridge_send_command(SPI_ID_WIFI_PROMISC_STOP,
                                          NULL,
                                          0,
                                          NULL,
                                          NULL,
                                          0,
                                          spi_bridge_get_timeout(SPI_ID_WIFI_PROMISC_STOP));
  if (err == ESP_ERR_NOT_SUPPORTED) {
    ESP_LOGW(TAG, "Promiscuous stop not supported over SPI");
  }
}

void wifi_service_start_channel_hopping(void) {
  spi_bridge_send_command(SPI_ID_WIFI_CH_HOP_START,
                          NULL,
                          0,
                          NULL,
                          NULL,
                          0,
                          spi_bridge_get_timeout(SPI_ID_WIFI_CH_HOP_START));
}

void wifi_service_stop_channel_hopping(void) {
  spi_bridge_send_command(SPI_ID_WIFI_CH_HOP_STOP,
                          NULL,
                          0,
                          NULL,
                          NULL,
                          0,
                          spi_bridge_get_timeout(SPI_ID_WIFI_CH_HOP_STOP));
}

static esp_err_t
region_command(spi_id_t command, const char *code, wifi_region_state_t *out_state) {
  if (out_state == NULL || (code != NULL && wifi_region_find(code) == WIFI_REGION_NOT_FOUND))
    return ESP_ERR_INVALID_ARG;
  memset(out_state, 0, sizeof(*out_state));
  spi_header_t header = {0};
  spi_wifi_region_t reply = {0};
  esp_err_t error = spi_bridge_send_command(command,
                                            (const uint8_t *)code,
                                            code != NULL ? WIFI_REGION_CODE_BYTES : 0,
                                            &header,
                                            (uint8_t *)&reply,
                                            sizeof(reply),
                                            REGION_QUERY_TIMEOUT_MS);
  if (error != ESP_OK)
    return error;
  char country[WIFI_REGION_CODE_SIZE] = {0};
  memcpy(country, reply.country, WIFI_REGION_CODE_BYTES);
  if (header.length != sizeof(reply) || reply.version != SPI_WIFI_REGION_VERSION ||
      wifi_region_find(country) == WIFI_REGION_NOT_FOUND || reply.policy > 1 ||
      reply.first_channel == 0 || reply.channel_count == 0 ||
      reply.first_channel + reply.channel_count - 1U > REGION_LAST_2G_CHANNEL ||
      (reply.channel_mask & ~REGION_CHANNEL_MASK) != 0 ||
      (code != NULL && (memcmp(country, code, WIFI_REGION_CODE_BYTES) != 0 || reply.policy != 1)))
    return ESP_ERR_INVALID_RESPONSE;
  *out_state = (wifi_region_state_t){.first_channel = reply.first_channel,
                                     .channel_count = reply.channel_count,
                                     .is_auto = reply.policy == 0,
                                     .channel_mask = reply.channel_mask};
  memcpy(out_state->code, country, sizeof(country));
  return ESP_OK;
}
