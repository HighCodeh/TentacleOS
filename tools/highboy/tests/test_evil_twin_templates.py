#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Host tests for Evil Twin captive portal templates, encoding, and P4/C5 protocol logic."""

from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
HOST_CC = os.environ.get("HIGHBOY_HOST_CC", "/usr/bin/cc")
P4_HTML_DIR = ROOT / "firmware_p4/assets/html/captive_portal"
C5_HTML_DIR = ROOT / "firmware_c5/assets/html/captive_portal"
P4_PROTO = ROOT / "firmware_p4/components/Service/spi_bridge/include/spi_protocol.h"
C5_PROTO = ROOT / "firmware_c5/components/Service/spi_bridge/include/spi_protocol.h"
P4_EVIL_TWIN = ROOT / "firmware_p4/components/Applications/wifi/evil_twin.c"
C5_EVIL_TWIN = ROOT / "firmware_c5/components/Applications/wifi/evil_twin.c"
P4_EVIL_TWIN_UI = ROOT / "firmware_p4/components/Applications/ui/screens/wifi/wifi_evil_twin_ui.c"
C5_WIFI_DISPATCHER = ROOT / "firmware_c5/components/Service/spi_bridge/wifi_dispatcher.c"
C5_WIFI_SERVICE = ROOT / "firmware_c5/components/Service/wifi/wifi_service.c"

STUB_HEADERS = {
    "esp_err.h": """
#pragma once
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_RESPONSE 0x106
#define ESP_ERR_TIMEOUT 0x107
static inline const char *esp_err_to_name(esp_err_t e) { (void)e; return "err"; }
""",
    "esp_log.h": """
#pragma once
static inline void stub_log_sink(const char *tag, const char *fmt, ...) {
  (void)tag; (void)fmt;
}
#define ESP_LOGI(tag, fmt, ...) stub_log_sink(tag, fmt, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) stub_log_sink(tag, fmt, ##__VA_ARGS__)
#define ESP_LOGE(tag, fmt, ...) stub_log_sink(tag, fmt, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) stub_log_sink(tag, fmt, ##__VA_ARGS__)
""",
    "esp_heap_caps.h": """
#pragma once
#include <stdlib.h>
#include <stdint.h>
#define MALLOC_CAP_SPIRAM (1u << 10)
#define MALLOC_CAP_8BIT (1u << 2)
extern int g_fail_psram;
static inline void *heap_caps_malloc(size_t n, uint32_t caps) {
  (void)caps;
  if (g_fail_psram) return NULL;
  return malloc(n);
}
static inline void *heap_caps_calloc(size_t count, size_t size, uint32_t caps) {
  (void)caps;
  if (g_fail_psram) return NULL;
  return calloc(count, size);
}
static inline void heap_caps_free(void *ptr) { free(ptr); }
""",
    "spi_protocol.h": """
#pragma once
#include <stdint.h>
#define SPI_CAT_WIFI 0x01
#define SPI_CMD(c, o) ((((uint16_t)(c)) << 8) | (uint16_t)(o))
#define SPI_MAX_PAYLOAD 255U
#define SPI_RESP_STATUS_SIZE 1U
#define SPI_WIFI_EVIL_TWIN_TMPL_MAX_SIZE 65535U
#define SPI_WIFI_EVIL_TWIN_TMPL_INDEX 0U
#define SPI_WIFI_EVIL_TWIN_TMPL_THANKS 1U
#define SPI_WIFI_EVIL_TWIN_TMPL_ALL 2U
#define SPI_WIFI_EVIL_TWIN_PAYLOAD_VERSION 1U
#define SPI_WIFI_EVIL_TWIN_BSSID_LEN 6U
#define SPI_WIFI_EVIL_TWIN_CHANNEL_LEN 1U
#define SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE 3U
#define SPI_WIFI_EVIL_TWIN_SUBMISSION_CHUNK_MAX 251U
#define SPI_WIFI_AP_CLIENT_MAX 8U
typedef struct __attribute__((packed)) { uint8_t mac[6]; int8_t rssi; } spi_wifi_ap_client_t;
typedef uint16_t spi_id_t;
typedef struct { uint16_t id; uint8_t len; uint8_t length; } spi_header_t;
enum {
  SPI_ID_WIFI_APP_EVIL_TWIN = SPI_CMD(SPI_CAT_WIFI, 0x26),
  SPI_ID_WIFI_EVIL_TWIN_TEMPLATE = SPI_CMD(SPI_CAT_WIFI, 0x41),
  SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT = SPI_CMD(SPI_CAT_WIFI, 0x42),
  SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION = SPI_CMD(SPI_CAT_WIFI, 0x43),
  SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS = SPI_CMD(SPI_CAT_WIFI, 0x44),
  SPI_ID_WIFI_GET_MAC = SPI_CMD(SPI_CAT_WIFI, 0x4E),
  SPI_ID_WIFI_GET_AP_CLIENT_COUNT = SPI_CMD(SPI_CAT_WIFI, 0x66),
  SPI_ID_WIFI_GET_AP_CLIENTS = SPI_CMD(SPI_CAT_WIFI, 0x67),
  SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN = SPI_CMD(SPI_CAT_WIFI, 0xA0),
  SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK = SPI_CMD(SPI_CAT_WIFI, 0xA1),
  SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR = SPI_CMD(SPI_CAT_WIFI, 0xA2),
};
""",
    "spi_bridge.h": """
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "spi_protocol.h"
esp_err_t spi_bridge_send_command(spi_id_t id, const uint8_t *payload, uint8_t len,
                                  spi_header_t *out_hdr, uint8_t *out_payload,
                                  size_t out_cap, uint32_t timeout_ms);
""",
    "spi_session.h": """
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "spi_protocol.h"
#define SPI_SESSION_INVALID_ID 0
uint32_t spi_session_start(spi_id_t id, const uint8_t *p, uint8_t l, void *a, void *b);
esp_err_t spi_session_stop(uint32_t id);
bool spi_session_is_active(uint32_t id);
""",
    "session_manager.h": """
#pragma once
#include "esp_err.h"
static inline esp_err_t session_manager_stop_active(void) { return ESP_OK; }
""",
    "led_control.h": """
#pragma once
extern int g_led_info_calls;
extern int g_led_error_calls;
static inline void led_signal_info(void) { g_led_info_calls++; }
static inline void led_signal_error(void) { g_led_error_calls++; }
""",
    "storage_assets.h": """
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
bool storage_assets_is_mounted(void);
void storage_assets_init(void);
uint8_t *storage_assets_load_file(const char *path, size_t *out_size);
""",
    "storage_impl.h": """
#pragma once
#include <stddef.h>
#include "esp_err.h"
esp_err_t storage_file_get_size(const char *path, size_t *size);
""",
    "storage_read.h": """
#pragma once
#include <stddef.h>
#include "esp_err.h"
esp_err_t storage_read_string(const char *path, char *buffer, size_t buffer_size);
""",
    "storage_write.h": """
#pragma once
#include "esp_err.h"
esp_err_t storage_write_string(const char *path, const char *data);
""",
    "tos_storage_paths.h": """
#pragma once
#define TOS_PATH_CAPTIVE "/tmp"
#define TOS_PATH_CAPTIVE_TMPL "/tmp"
#define TOS_PATH_WIFI_LOOT "/tmp/loot"
#define TOS_PATH_WIFI_LOOT_CAPTIVE "/tmp/loot/captive_portal"
""",
    "tos_flash_paths.h": """
#pragma once
#define FLASH_CAPTIVE_HTML_INDEX "html/captive_portal/evil_twin_index.html"
#define FLASH_CAPTIVE_HTML_THANKS "html/captive_portal/evil_twin_thank_you.html"
""",
    "cJSON.h": """
#pragma once
#include <stddef.h>
#include <stdbool.h>
typedef struct cJSON {
  int kind;
  char *key;
  char *str;
  struct cJSON *child;
  struct cJSON *next;
} cJSON;
cJSON *cJSON_CreateArray(void);
cJSON *cJSON_CreateObject(void);
cJSON *cJSON_AddStringToObject(cJSON *obj, const char *name, const char *val);
void cJSON_AddItemToArray(cJSON *arr, cJSON *item);
bool cJSON_IsArray(const cJSON *item);
bool cJSON_IsObject(const cJSON *item);
cJSON *cJSON_Parse(const char *str);
char *cJSON_PrintUnformatted(const cJSON *item);
void cJSON_Delete(cJSON *item);
""",
    "esp_netif.h": """
#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>
typedef struct { uint32_t addr; } esp_ip4_addr_t;
typedef struct { esp_ip4_addr_t ip; } esp_netif_ip_info_t;
typedef void esp_netif_t;
#define ESP_NETIF_OP_SET 1
#define ESP_NETIF_CAPTIVEPORTAL_URI 114
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(ip) 192,168,4,1
static inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *k) { (void)k; return NULL; }
static inline esp_err_t esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *i) { (void)n; (void)i; return ESP_FAIL; }
static inline esp_err_t esp_netif_dhcps_stop(esp_netif_t *n) { (void)n; return ESP_OK; }
static inline esp_err_t esp_netif_dhcps_start(esp_netif_t *n) { (void)n; return ESP_OK; }
static inline esp_err_t esp_netif_dhcps_option(esp_netif_t *n, int op, int id, void *v, uint32_t l) {
  (void)n; (void)op; (void)id; (void)v; (void)l; return ESP_OK;
}
""",
    "esp_wifi_types.h": """
#pragma once
#include <stdint.h>
typedef struct {
  uint8_t bssid[6];
  uint8_t primary;
} wifi_ap_record_t;
""",
    "freertos/FreeRTOS.h": """
#pragma once
#include <stdint.h>
typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef struct { int locked; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {0}
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
#define pdTRUE 1
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
""",
    "freertos/semphr.h": """
#pragma once
#include "freertos/FreeRTOS.h"
typedef void *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
void vSemaphoreDelete(SemaphoreHandle_t s);
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t);
BaseType_t xSemaphoreGive(SemaphoreHandle_t s);
""",
    "freertos/task.h": """
#pragma once
#include "freertos/FreeRTOS.h"
static inline void vTaskDelay(TickType_t t) { (void)t; }
static inline void vTaskDelete(void *h) { (void)h; }
static inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *n, uint32_t s,
                                                 void *a, int p, void *h, int c) {
  (void)fn; (void)n; (void)s; (void)a; (void)p; (void)h; (void)c; return pdTRUE;
}
""",
    "sys_prio.h": """
#pragma once
#define SYS_PRIO_SERVICE_LO 3
#define SYS_CORE_MAIN 0
""",
    "dns_server.h": """
#pragma once
static inline void start_dns_server(void) {}
static inline void stop_dns_server(void) {}
""",
    "captive_portal_service.h": """
#pragma once
#include "http_server_service.h"
typedef struct {
  const httpd_uri_t *routes;
  size_t route_count;
  httpd_handler_t portal_handler;
  const char *portal_path;
} captive_portal_service_config_t;
static inline esp_err_t captive_portal_service_start(const captive_portal_service_config_t *config) {
  if (config == NULL) return ESP_ERR_INVALID_ARG;
  esp_err_t err = start_web_server();
  if (err != ESP_OK) return err;
  for (size_t index = 0; index < config->route_count; ++index) {
    err = http_service_register_uri(&config->routes[index]);
    if (err != ESP_OK) return err;
  }
  return http_service_register_404_handler(NULL);
}
static inline esp_err_t captive_portal_service_stop(void) { return stop_http_server(); }
""",
    "wifi_service.h": """
#pragma once
#include <stdint.h>
#include "esp_err.h"
static inline void wifi_service_change_to_hotspot(const char *ssid) { (void)ssid; }
static inline int wifi_service_change_to_hotspot_with_bssid(const char *ssid, const uint8_t *bssid) {
  (void)ssid; (void)bssid; return 0;
}
esp_err_t wifi_service_change_to_hotspot_with_bssid_and_channel(
    const char *ssid, const uint8_t *bssid, uint8_t channel);
static inline void wifi_service_stop_hotspot(void) {}
""",
    "http_server_service.h": """
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "esp_err.h"
#define HTTPD_RESP_USE_STRLEN (-1)
#define HTTPD_SOCK_ERR_TIMEOUT (-2)
#define HTTP_GET 1
#define HTTP_POST 3
typedef enum {
  HTTP_STATUS_FORBIDDEN_403 = 403,
  HTTP_STATUS_NOT_FOUND_404 = 404,
  HTTP_STATUS_BAD_REQUEST_400 = 400,
  HTTP_STATUS_INTERNAL_ERROR_500 = 500,
} http_status_t;
typedef int httpd_err_code_t;
typedef struct httpd_req {
  const char *uri;
  int method;
  size_t content_len;
  const char *body;
  size_t body_off;
} httpd_req_t;
typedef esp_err_t (*httpd_handler_t)(httpd_req_t *req);
typedef esp_err_t (*httpd_err_handler_func_t)(httpd_req_t *req, httpd_err_code_t err);
typedef struct {
  const char *uri;
  int method;
  httpd_handler_t handler;
} httpd_uri_t;
esp_err_t start_web_server(void);
esp_err_t stop_http_server(void);
esp_err_t http_service_register_uri(const httpd_uri_t *uri);
esp_err_t http_service_register_404_handler(httpd_err_handler_func_t fn);
bool http_service_request_is_loopback(const httpd_req_t *req);
esp_err_t http_service_send_response(httpd_req_t *req, const char *buf, ssize_t len);
esp_err_t http_service_send_error(httpd_req_t *req, http_status_t code, const char *msg);
esp_err_t http_service_query_key_value(const char *buf, const char *key, char *out, size_t sz);
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *field, const char *val);
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status);
esp_err_t httpd_resp_send(httpd_req_t *req, const char *buf, ssize_t len);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *field, char *val, size_t sz);
int httpd_req_recv(httpd_req_t *req, char *buf, size_t sz);
""",
}

COMMON_CJSON_STUB = """
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "cJSON.h"

static char *stub_strdup(const char *value) {
  size_t length = strlen(value) + 1U;
  char *copy = malloc(length);
  if (copy) memcpy(copy, value, length);
  return copy;
}

cJSON *cJSON_CreateArray(void) {
  cJSON *c = calloc(1, sizeof(*c));
  if (c) c->kind = 1;
  return c;
}
cJSON *cJSON_CreateObject(void) {
  cJSON *c = calloc(1, sizeof(*c));
  if (c) c->kind = 2;
  return c;
}
cJSON *cJSON_AddStringToObject(cJSON *obj, const char *name, const char *val) {
  if (!obj || obj->kind != 2 || !name || !val) return NULL;
  cJSON *field = calloc(1, sizeof(*field));
  if (!field) return NULL;
  field->kind = 3;
  field->key = stub_strdup(name);
  field->str = stub_strdup(val);
  if (!field->key || !field->str) {
    free(field->key);
    free(field->str);
    free(field);
    return NULL;
  }
  if (!obj->child) obj->child = field;
  else {
    cJSON *cur = obj->child;
    while (cur->next) cur = cur->next;
    cur->next = field;
  }
  return field;
}
void cJSON_AddItemToArray(cJSON *arr, cJSON *item) {
  if (!arr || !item) return;
  if (!arr->child) { arr->child = item; return; }
  cJSON *cur = arr->child;
  while (cur->next) cur = cur->next;
  cur->next = item;
}
bool cJSON_IsArray(const cJSON *item) { return item && item->kind == 1; }
bool cJSON_IsObject(const cJSON *item) { return item && item->kind == 2; }
cJSON *cJSON_Parse(const char *str) {
  if (!str) return NULL;
  const char *p = str;
  if (*p == '{') {
    cJSON *obj = cJSON_CreateObject();
    if (!obj) return NULL;
    p++;
    while ((p = strchr(p, '"')) != NULL) {
      const char *key_end = strchr(p + 1, '"');
      if (!key_end) break;
      char key[128];
      size_t key_len = (size_t)(key_end - p - 1);
      if (key_len >= sizeof(key)) { cJSON_Delete(obj); return NULL; }
      memcpy(key, p + 1, key_len);
      key[key_len] = '\\0';
      const char *value_start = strchr(key_end + 1, '"');
      if (!value_start) break;
      const char *value_end = strchr(value_start + 1, '"');
      if (!value_end) break;
      char value[2048];
      size_t value_len = (size_t)(value_end - value_start - 1);
      if (value_len >= sizeof(value)) { cJSON_Delete(obj); return NULL; }
      memcpy(value, value_start + 1, value_len);
      value[value_len] = '\\0';
      if (!cJSON_AddStringToObject(obj, key, value)) { cJSON_Delete(obj); return NULL; }
      p = value_end + 1;
    }
    return obj;
  }
  if (*p != '[') return NULL;
  cJSON *arr = cJSON_CreateArray();
  while ((p = strchr(p, '{')) != NULL) {
    const char *end = strchr(p, '}');
    if (!end) break;
    size_t object_len = (size_t)(end - p + 1);
    char *object = malloc(object_len + 1);
    if (!object) { cJSON_Delete(arr); return NULL; }
    memcpy(object, p, object_len);
    object[object_len] = '\\0';
    cJSON *entry = cJSON_Parse(object);
    free(object);
    if (!entry) { cJSON_Delete(arr); return NULL; }
    cJSON_AddItemToArray(arr, entry);
    p = end + 1;
  }
  return arr;
}
char *cJSON_PrintUnformatted(const cJSON *item) {
  if (!item || (item->kind != 1 && item->kind != 2)) return NULL;
  size_t cap = 8192;
  char *out = malloc(cap);
  size_t pos = 0;
  out[pos++] = (item->kind == 1) ? '[' : '{';
  int first = 1;
  for (cJSON *c = item->child; c; c = c->next) {
    if (!first) out[pos++] = ',';
    first = 0;
    if (item->kind == 1 && c->kind == 2) {
      char *entry = cJSON_PrintUnformatted(c);
      if (!entry) { free(out); return NULL; }
      pos += (size_t)snprintf(out + pos, cap - pos, "%s", entry);
      free(entry);
      continue;
    }
    if (item->kind == 2)
      pos += (size_t)snprintf(out + pos, cap - pos, "\\"%s\\":", c->key ? c->key : "");
    pos += (size_t)snprintf(out + pos, cap - pos, "\\"%s\\"", c->str ? c->str : "");
  }
  out[pos++] = (item->kind == 1) ? ']' : '}';
  out[pos] = '\\0';
  return out;
}
void cJSON_Delete(cJSON *item) {
  while (item) {
    cJSON *next = item->next;
    cJSON_Delete(item->child);
    free(item->key);
    free(item->str);
    free(item);
    item = next;
  }
}
"""

P4_HARNESS = COMMON_CJSON_STUB + """
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "evil_twin.h"
#include "spi_protocol.h"
#include "spi_session.h"
#include "storage_assets.h"
#include "storage_impl.h"
#include "storage_read.h"
#include "storage_write.h"

int g_fail_psram = 0;
int g_led_info_calls = 0;
int g_led_error_calls = 0;

static uint8_t s_rx_buf[40000];
static size_t s_rx_len = 0;
static uint8_t s_last_slot = 0xFF;
static uint16_t s_last_total = 0;
static int s_chunk_calls = 0;
static int s_clear_calls = 0;
static int s_fail_chunk_at = -1;
static uint32_t s_last_timeout_ms = 0;
static char s_saved_json[4096];
static int s_write_should_fail = 0;
static int s_file_has_data = 0;
static int s_start_failures = 0;
static int s_start_calls = 0;
static int s_stop_failures = 0;
static int s_stop_calls = 0;
static uint32_t s_active_session_id = SPI_SESSION_INVALID_ID;

uint32_t spi_session_start(spi_id_t id,
                           const uint8_t *payload,
                           uint8_t len,
                           void *on_stream,
                           void *on_lost) {
  (void)id;
  (void)payload;
  (void)len;
  (void)on_stream;
  (void)on_lost;
  s_start_calls++;
  if (s_start_failures > 0) {
    s_start_failures--;
    return SPI_SESSION_INVALID_ID;
  }
  s_active_session_id = 1;
  return s_active_session_id;
}

esp_err_t spi_session_stop(uint32_t id) {
  s_stop_calls++;
  if (id != s_active_session_id)
    return ESP_ERR_NOT_FOUND;
  if (s_stop_failures > 0) {
    s_stop_failures--;
    return ESP_ERR_TIMEOUT;
  }
  s_active_session_id = SPI_SESSION_INVALID_ID;
  return ESP_OK;
}

bool spi_session_is_active(uint32_t id) {
  return id != SPI_SESSION_INVALID_ID && id == s_active_session_id;
}

esp_err_t spi_bridge_send_command(spi_id_t id, const uint8_t *payload, uint8_t len,
                                  spi_header_t *out_hdr, uint8_t *out_payload,
                                  size_t out_cap, uint32_t timeout_ms) {
  (void)out_hdr;
  s_last_timeout_ms = timeout_ms;
  if (id == SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN) {
    assert(len == 3);
    s_last_total = (uint16_t)(payload[0] | (payload[1] << 8));
    s_last_slot = payload[2];
    s_rx_len = 0;
    s_chunk_calls = 0;
    return ESP_OK;
  }
  if (id == SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK) {
    if (s_fail_chunk_at == s_chunk_calls) return ESP_FAIL;
    s_chunk_calls++;
    assert(len > 0 && len <= 252);
    assert(s_rx_len + len <= sizeof(s_rx_buf));
    memcpy(s_rx_buf + s_rx_len, payload, len);
    s_rx_len += len;
    return ESP_OK;
  }
  if (id == SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR) {
    assert(len == 1);
    s_clear_calls++;
    return ESP_OK;
  }
  if (id == SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION) {
    const char *json = "{\\"first_name\\":\\"João\\",\\"birth_date\\":\\"1990-01-01\\"}";
    size_t total = strlen(json);
    size_t offset = (size_t)payload[1] | ((size_t)payload[2] << 8);
    assert(payload[0] == 0 && offset < total && out_payload != NULL &&
           out_cap >= total - offset + SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE);
    out_payload[0] = (uint8_t)(total & 0xFFU);
    out_payload[1] = (uint8_t)(total >> 8);
    out_payload[2] = (uint8_t)(total - offset);
    memcpy(out_payload + SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE, json + offset, total - offset);
    if (out_hdr) out_hdr->length = (uint8_t)(SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE + total - offset);
    return ESP_OK;
  }
  if (id == SPI_ID_WIFI_GET_AP_CLIENTS) {
    spi_wifi_ap_client_t clients[2] = {
        {{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}, -42},
        {{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02}, -61},
    };
    assert(out_payload != NULL && out_cap >= 1U + sizeof(clients));
    out_payload[0] = 2;
    memcpy(out_payload + 1, clients, sizeof(clients));
    if (out_hdr) out_hdr->length = (uint8_t)(1U + sizeof(clients));
    return ESP_OK;
  }
  return ESP_OK;
}

bool storage_assets_is_mounted(void) { return false; }
void storage_assets_init(void) {}
uint8_t *storage_assets_load_file(const char *path, size_t *out_size) {
  (void)path;
  if (out_size) *out_size = 0;
  return NULL;
}
esp_err_t storage_file_get_size(const char *path, size_t *size) {
  (void)path;
  if (!s_file_has_data) return ESP_ERR_NOT_FOUND;
  *size = strlen(s_saved_json);
  return ESP_OK;
}
esp_err_t storage_read_string(const char *path, char *buffer, size_t buffer_size) {
  (void)path;
  if (!s_file_has_data) return ESP_ERR_NOT_FOUND;
  strncpy(buffer, s_saved_json, buffer_size - 1);
  buffer[buffer_size - 1] = '\\0';
  return ESP_OK;
}
esp_err_t storage_write_string(const char *path, const char *data) {
  (void)path;
  if (s_write_should_fail) return ESP_FAIL;
  strncpy(s_saved_json, data, sizeof(s_saved_json) - 1);
  s_saved_json[sizeof(s_saved_json) - 1] = '\\0';
  s_file_has_data = 1;
  return ESP_OK;
}

static void write_file(const char *dir, const char *name, const void *data, size_t len) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  FILE *f = fopen(path, "wb");
  assert(f != NULL);
  if (len > 0) assert(fwrite(data, 1, len, f) == len);
  fclose(f);
}

static void make_template(const char *root,
                          const char *name,
                          const char *file,
                          const void *data,
                          size_t len) {
  char template_dir[512];
  snprintf(template_dir, sizeof(template_dir), "%s/%s", root, name);
  assert(mkdir(template_dir, 0755) == 0);
  write_file(template_dir, file, data, len);
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const char *dir = argv[1];

  char max_ssid[33];
  memset(max_ssid, 'A', sizeof(max_ssid) - 1U);
  max_ssid[sizeof(max_ssid) - 1U] = '\\0';
  const uint8_t max_ssid_bssid[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
  s_start_calls = 0;
  evil_twin_start_attack_with_bssid_channel(max_ssid, max_ssid_bssid, 6);
  assert(s_start_calls == 1);
  evil_twin_stop_attack();

  assert(evil_twin_is_template_name_valid("feijao"));
  assert(evil_twin_is_template_name_valid("caf\\xc3\\xa9"));
  assert(evil_twin_is_template_name_valid("template.v2"));
  assert(!evil_twin_is_template_name_valid(NULL));
  assert(!evil_twin_is_template_name_valid(""));
  assert(!evil_twin_is_template_name_valid(".feijao"));
  assert(!evil_twin_is_template_name_valid("._feijao"));
  assert(!evil_twin_is_template_name_valid(".DS_Store"));
  assert(!evil_twin_is_template_name_valid("../feijao"));
  assert(!evil_twin_is_template_name_valid("sub/feijao"));
  assert(!evil_twin_is_template_name_valid("sub\\\\feijao"));

  make_template(dir, "zeta", "index.html", "<h1>Zeta</h1>", 13);
  make_template(dir, "cafe", "index.html", "<h1>Caf\\xc3\\xa9</h1>", 14);
  char cafe_dir[512];
  snprintf(cafe_dir, sizeof(cafe_dir), "%s/cafe", dir);
  write_file(cafe_dir, "thank_you.html", "<h1>Obrigado</h1>", 17);
  make_template(dir, "feijao", "index.html", "<form></form>", 13);
  char feijao_dir[512];
  snprintf(feijao_dir, sizeof(feijao_dir), "%s/feijao", dir);
  write_file(feijao_dir, "thank_you.html", "<h1>OK</h1>", 11);
  make_template(dir, "short", "index.html", "<p>Hi</p>", 9);
  make_template(dir, "arquivo.zip", "index.html", "PK\\x03\\x04\\0", 5);
  make_template(dir, "zero", "index.html", "", 0);
  make_template(dir, "binary", "index.html", "abc\\0def", 7);
  /* Latin-1 "você" / "não" / "ç" must be rejected as invalid UTF-8 */
  const uint8_t latin1_voce[] = {'<', 'p', '>', 'v', 'o', 'c', 0xEA, '<', '/', 'p', '>'};
  make_template(dir, "latin1_voce", "index.html", latin1_voce, sizeof(latin1_voce));
  const uint8_t latin1_nao[] = {'n', 0xE3, 'o'};
  make_template(dir, "latin1_nao", "index.html", latin1_nao, sizeof(latin1_nao));

  /* Valid UTF-8 sequences and RFC 3629 edge rejections */
  const uint8_t valid_utf8_bom[] = {0xEF, 0xBB, 0xBF, 'o', 'k', 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x94, 0x90};
  assert(evil_twin_is_valid_utf8(valid_utf8_bom, sizeof(valid_utf8_bom)));
  const uint8_t overlong_2[] = {0xC0, 0xAF};
  assert(!evil_twin_is_valid_utf8(overlong_2, sizeof(overlong_2)));
  const uint8_t overlong_3[] = {0xE0, 0x80, 0xAF};
  assert(!evil_twin_is_valid_utf8(overlong_3, sizeof(overlong_3)));
  const uint8_t overlong_4[] = {0xF0, 0x80, 0x80, 0xAF};
  assert(!evil_twin_is_valid_utf8(overlong_4, sizeof(overlong_4)));
  const uint8_t surrogate[] = {0xED, 0xA0, 0x80};
  assert(!evil_twin_is_valid_utf8(surrogate, sizeof(surrogate)));
  const uint8_t above_max[] = {0xF4, 0x90, 0x80, 0x80};
  assert(!evil_twin_is_valid_utf8(above_max, sizeof(above_max)));
  const uint8_t bare_cont[] = {0x80};
  assert(!evil_twin_is_valid_utf8(bare_cont, sizeof(bare_cont)));
  const uint8_t trunc_eof[] = {'a', 0xC3};
  assert(!evil_twin_is_valid_utf8(trunc_eof, sizeof(trunc_eof)));
  /* UTF-8 multibyte sequence split right across 256-byte streaming chunk boundary */
  uint8_t boundary_ok[260];
  memset(boundary_ok, 'a', sizeof(boundary_ok));
  boundary_ok[255] = 0xC3;
  boundary_ok[256] = 0xA7; /* 'ç' */
  make_template(dir, "boundary_ok", "index.html", boundary_ok, sizeof(boundary_ok));
  uint8_t boundary_bad[260];
  memset(boundary_bad, 'a', sizeof(boundary_bad));
  boundary_bad[255] = 0xC3;
  boundary_bad[256] = 0x61; /* invalid continuation */
  make_template(dir, "boundary_bad", "index.html", boundary_bad, sizeof(boundary_bad));

  char huge[65536];
  memset(huge, 'a', sizeof(huge));
  make_template(dir, "huge", "index.html", huge, sizeof(huge));
  char missing_index[512];
  snprintf(missing_index, sizeof(missing_index), "%s/missing_index", dir);
  assert(mkdir(missing_index, 0755) == 0);

  /* Sorted full list + truncation returns alphabetically first entries */
  evil_twin_template_catalog_t full_cat;
  assert(evil_twin_catalog_load(dir, &full_cat) == ESP_OK);
  assert(full_cat.count == 5);
  assert(!full_cat.is_truncated);
  assert(full_cat.skipped_template_count == 8); /* arquivo, zero, binary, two Latin-1, boundary_bad, huge, missing index */
  assert(strcmp(full_cat.names[0], "boundary_ok") == 0);
  assert(strcmp(full_cat.names[1], "cafe") == 0);
  assert(strcmp(full_cat.names[2], "feijao") == 0);
  assert(strcmp(full_cat.names[3], "short") == 0);
  assert(strcmp(full_cat.names[4], "zeta") == 0);
  assert(full_cat.has_thanks[0] == false);
  assert(full_cat.has_thanks[1] == true);
  assert(full_cat.has_thanks[2] == true);
  assert(full_cat.has_thanks[4] == false);
  evil_twin_catalog_free(&full_cat);

  /* Truncated capacity retains the alphabetically first 3 entries, regardless of readdir order */
  evil_twin_template_catalog_t small_cat;
  assert(evil_twin_catalog_load_cap(dir, 3, &small_cat) == ESP_OK);
  assert(small_cat.count == 3);
  assert(small_cat.is_truncated);
  assert(strcmp(small_cat.names[0], "boundary_ok") == 0);
  assert(strcmp(small_cat.names[1], "cafe") == 0);
  assert(strcmp(small_cat.names[2], "feijao") == 0);
  evil_twin_catalog_free(&small_cat);

  /* 25-file pagination dir created in reverse alphabetical order */
  char paged_dir[512];
  snprintf(paged_dir, sizeof(paged_dir), "%s_paged", dir);
  assert(mkdir(paged_dir, 0755) == 0);
  for (int i = 24; i >= 0; --i) {
    char nm[32];
    snprintf(nm, sizeof(nm), "tpl_%02d", i);
    make_template(paged_dir, nm, "index.html", "<p>ok</p>", 9);
  }
  evil_twin_template_catalog_t paged_cat;
  assert(evil_twin_catalog_load(paged_dir, &paged_cat) == ESP_OK);
  assert(paged_cat.count == 25);
  assert(!paged_cat.is_truncated);
  assert(strcmp(paged_cat.names[0], "tpl_00") == 0);
  assert(strcmp(paged_cat.names[19], "tpl_19") == 0);
  assert(strcmp(paged_cat.names[24], "tpl_24") == 0);
  evil_twin_catalog_free(&paged_cat);

  char first5[5][EVIL_TWIN_TMPL_NAME_MAX];
  size_t count = 0;
  assert(evil_twin_list_templates(paged_dir, first5, 5, &count) == ESP_OK);
  assert(count == 5);
  assert(strcmp(first5[0], "tpl_00") == 0);
  assert(strcmp(first5[4], "tpl_04") == 0);

  /* PSRAM failure returns ESP_ERR_NO_MEM cleanly */
  g_fail_psram = 1;
  assert(evil_twin_catalog_load(paged_dir, &paged_cat) == ESP_ERR_NO_MEM);
  g_fail_psram = 0;

  assert(evil_twin_list_templates("/nonexistent_highboy_dir", first5, 4, &count) == ESP_ERR_NOT_FOUND);

  char multi[600];
  memset(multi, 'X', sizeof(multi) - 1);
  multi[sizeof(multi) - 1] = '!';
  write_file(dir, "multi.html", multi, sizeof(multi));

  char full[512];
  snprintf(full, sizeof(full), "%s/multi.html", dir);
  assert(evil_twin_upload_template_slot(full, SPI_WIFI_EVIL_TWIN_TMPL_THANKS));
  assert(s_last_slot == SPI_WIFI_EVIL_TWIN_TMPL_THANKS);
  assert(s_last_total == sizeof(multi));
  assert(s_rx_len == sizeof(multi));
  assert(s_chunk_calls == 3);
  assert(memcmp(s_rx_buf, multi, sizeof(multi)) == 0);

  s_fail_chunk_at = 1;
  s_clear_calls = 0;
  assert(!evil_twin_upload_template_slot(full, SPI_WIFI_EVIL_TWIN_TMPL_INDEX));
  assert(s_clear_calls == 1);
  s_fail_chunk_at = -1;

  snprintf(full, sizeof(full), "%s/binary.html", dir);
  assert(!evil_twin_upload_template_slot(full, SPI_WIFI_EVIL_TWIN_TMPL_INDEX));
  snprintf(full, sizeof(full), "%s/latin1_voce.html", dir);
  assert(!evil_twin_upload_template_slot(full, SPI_WIFI_EVIL_TWIN_TMPL_INDEX));
  snprintf(full, sizeof(full), "%s/huge.html", dir);
  assert(!evil_twin_upload_template_slot(full, SPI_WIFI_EVIL_TWIN_TMPL_INDEX));
  assert(!evil_twin_upload_template_slot(full, 2));

  char submission[EVIL_TWIN_SUBMISSION_JSON_MAX];
  assert(evil_twin_get_submission(0, submission, sizeof(submission)) == ESP_OK);
  assert(strstr(submission, "first_name") != NULL);
  assert(s_last_timeout_ms >= 1000);

  evil_twin_hotspot_client_t clients[2] = {0};
  size_t client_count = 0;
  assert(evil_twin_get_hotspot_clients(clients, 2, &client_count) == ESP_OK);
  assert(client_count == 2);
  assert(clients[0].mac[5] == 0x01 && clients[0].rssi == -42);
  assert(clients[1].mac[5] == 0x02 && clients[1].rssi == -61);

  g_led_info_calls = 0;
  g_led_error_calls = 0;
  assert(evil_twin_save_submission("{\\"first_name\\":\\"caf\\xc3\\xa9\\",\\"last_name\\":\\"Silva\\"}") == ESP_OK);
  assert(g_led_info_calls == 1 && g_led_error_calls == 0);
  assert(evil_twin_save_submission("{\\"first_name\\":\\"segunda\\",\\"birth_date\\":\\"2000-02-02\\"}") == ESP_OK);
  assert(strstr(s_saved_json, "caf\\xc3\\xa9") != NULL);
  assert(strstr(s_saved_json, "segunda") != NULL);
  s_write_should_fail = 1;
  assert(evil_twin_save_submission("{\\"first_name\\":\\"falha\\"}") != ESP_OK);
  assert(g_led_error_calls == 1);

  s_start_failures = 2;
  s_start_calls = 0;
  evil_twin_start_attack("TestAP");
  assert(s_start_calls == 3);
  assert(evil_twin_is_hotspot_active());
  s_stop_failures = 1;
  s_stop_calls = 0;
  evil_twin_stop_attack();
  assert(s_stop_calls == 2);
  assert(!evil_twin_is_hotspot_active());
  evil_twin_start_attack("TestAP");
  s_stop_failures = 3;
  s_stop_calls = 0;
  g_led_error_calls = 0;
  evil_twin_stop_attack();
  assert(s_stop_calls == 3);
  assert(g_led_error_calls == 1);
  assert(evil_twin_is_hotspot_active());
  s_stop_failures = 0;
  evil_twin_stop_attack();
  assert(!evil_twin_is_hotspot_active());

  evil_twin_start_attack("TestAP");
  assert(evil_twin_is_hotspot_active());
  s_active_session_id = SPI_SESSION_INVALID_ID;
  assert(!evil_twin_is_hotspot_active());
  s_active_session_id = 2;
  assert(!evil_twin_is_hotspot_active());
  evil_twin_stop_attack();
  assert(s_active_session_id == 2);
  s_active_session_id = SPI_SESSION_INVALID_ID;
  s_start_failures = 3;
  evil_twin_start_attack("TestAP");
  assert(!evil_twin_is_hotspot_active());
  evil_twin_start_attack("TestAP");
  assert(evil_twin_is_hotspot_active());
  evil_twin_stop_attack();

  return 0;
}
"""

C5_HARNESS = COMMON_CJSON_STUB + """
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "evil_twin.h"
#include "http_server_service.h"
#include "spi_protocol.h"
#include "storage_assets.h"
#include "freertos/semphr.h"
#include "wifi_deauther.h"

int g_fail_psram = 0;

static httpd_uri_t s_uris[8];
static size_t s_uri_count = 0;
static char s_resp_type[64];
static char s_resp_body[4096];
static ssize_t s_resp_len = 0;
static const char *s_flash_index = "<html>default-index</html>";
static const char *s_flash_thanks = "<html>default-thanks</html>";
static bool s_allow_loopback = false;
static int s_deauth_start_calls = 0;
static int s_deauth_stop_calls = 0;
static wifi_ap_record_t s_deauth_target;
static bool s_deauth_broadcast = false;
static uint8_t s_hotspot_bssid[SPI_WIFI_EVIL_TWIN_BSSID_LEN];
static bool s_has_hotspot_bssid = false;
static uint8_t s_hotspot_channel = 0;
static esp_err_t s_hotspot_result = ESP_OK;

esp_err_t wifi_service_change_to_hotspot_with_bssid_and_channel(
    const char *ssid, const uint8_t *bssid, uint8_t channel) {
  assert(ssid != NULL);
  s_has_hotspot_bssid = bssid != NULL;
  if (s_has_hotspot_bssid) memcpy(s_hotspot_bssid, bssid, sizeof(s_hotspot_bssid));
  s_hotspot_channel = channel;
  return s_hotspot_result;
}

bool wifi_deauther_start(const wifi_ap_record_t *ap_record,
                         wifi_deauther_frame_type_t type,
                         bool is_broadcast) {
  assert(ap_record != NULL);
  assert(type == WIFI_DEAUTHER_TYPE_AUTO);
  s_deauth_start_calls++;
  s_deauth_target = *ap_record;
  s_deauth_broadcast = is_broadcast;
  return true;
}

void wifi_deauther_stop(void) { s_deauth_stop_calls++; }

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)malloc(1); }
void vSemaphoreDelete(SemaphoreHandle_t s) { free(s); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }

bool storage_assets_is_mounted(void) { return true; }
void storage_assets_init(void) {}
uint8_t *storage_assets_load_file(const char *path, size_t *out_size) {
  const char *src = strstr(path, "thank") ? s_flash_thanks : s_flash_index;
  size_t n = strlen(src);
  uint8_t *b = malloc(n + 1);
  memcpy(b, src, n + 1);
  if (out_size) *out_size = n;
  return b;
}

esp_err_t start_web_server(void) { s_uri_count = 0; return ESP_OK; }
esp_err_t stop_http_server(void) { return ESP_OK; }
esp_err_t http_service_register_uri(const httpd_uri_t *uri) {
  s_uris[s_uri_count++] = *uri;
  return ESP_OK;
}
esp_err_t http_service_register_404_handler(httpd_err_handler_func_t fn) { (void)fn; return ESP_OK; }
bool http_service_request_is_loopback(const httpd_req_t *req) { (void)req; return s_allow_loopback; }
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type) {
  (void)req;
  strncpy(s_resp_type, type, sizeof(s_resp_type) - 1);
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *f, const char *v) {
  (void)req; (void)f; (void)v; return ESP_OK;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *s) { (void)req; (void)s; return ESP_OK; }
esp_err_t httpd_resp_send(httpd_req_t *req, const char *b, ssize_t l) {
  return http_service_send_response(req, b, l);
}
esp_err_t http_service_send_response(httpd_req_t *req, const char *buf, ssize_t len) {
  (void)req;
  size_t n = (len == HTTPD_RESP_USE_STRLEN) ? strlen(buf) : (size_t)len;
  assert(n < sizeof(s_resp_body));
  memcpy(s_resp_body, buf, n);
  s_resp_body[n] = '\\0';
  s_resp_len = (ssize_t)n;
  return ESP_OK;
}
esp_err_t http_service_send_error(httpd_req_t *req, http_status_t code, const char *msg) {
  (void)req; (void)code; (void)msg; return ESP_FAIL;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *f, char *v, size_t sz) {
  (void)req; (void)f; if (sz) v[0] = '\\0'; return ESP_OK;
}
int httpd_req_recv(httpd_req_t *req, char *buf, size_t sz) {
  if (!req->body) return 0;
  size_t avail = strlen(req->body) - req->body_off;
  if (avail == 0) return 0;
  size_t n = (avail < sz) ? avail : sz;
  memcpy(buf, req->body + req->body_off, n);
  req->body_off += n;
  return (int)n;
}
esp_err_t http_service_query_key_value(const char *buf, const char *key, char *out, size_t sz) {
  char needle[64];
  snprintf(needle, sizeof(needle), "%s=", key);
  const char *p = strstr(buf, needle);
  if (!p) return ESP_ERR_NOT_FOUND;
  p += strlen(needle);
  const char *amp = strchr(p, '&');
  size_t n = amp ? (size_t)(amp - p) : strlen(p);
  if (n >= sz) n = sz - 1;
  memcpy(out, p, n);
  out[n] = '\\0';
  return ESP_OK;
}

static httpd_handler_t find_handler(const char *uri, int method) {
  for (size_t i = 0; i < s_uri_count; ++i) {
    if (strcmp(s_uris[i].uri, uri) == 0 && s_uris[i].method == method)
      return s_uris[i].handler;
  }
  assert(0 && "handler not registered");
  return NULL;
}

int main(void) {
  assert(evil_twin_start_attack("TestAP") == ESP_OK);
  assert(!s_has_hotspot_bssid);
  const uint8_t target_bssid[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x49};
  const uint8_t portal_bssid[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x48};
  assert(evil_twin_start_attack_with_template_bssid_channel(
             "TargetAP", NULL, target_bssid, 6) == ESP_OK);
  assert(s_has_hotspot_bssid);
  assert(memcmp(s_hotspot_bssid, portal_bssid, sizeof(portal_bssid)) == 0);
  assert(s_hotspot_channel == 6);
  assert(s_deauth_start_calls == 1);
  assert(memcmp(s_deauth_target.bssid, target_bssid, sizeof(target_bssid)) == 0);
  assert(s_deauth_target.primary == 6);
  assert(s_deauth_broadcast);
  evil_twin_stop_attack();
  assert(s_deauth_stop_calls == 1);

  const uint8_t reported_target[] = {0x48, 0x51, 0xCF, 0x41, 0x72, 0x83};
  const uint8_t expected_portal[] = {0x48, 0x51, 0xCF, 0x41, 0x72, 0x82};
  assert(evil_twin_start_attack_with_bssid("ReportedAP", reported_target) == ESP_OK);
  assert(memcmp(s_hotspot_bssid, expected_portal, sizeof(expected_portal)) == 0);
  assert(reported_target[5] == 0x83);
  evil_twin_stop_attack();

  for (uint16_t suffix = 0; suffix <= UINT8_MAX; ++suffix) {
    uint8_t selected_bssid[] = {0x02, 0x11, 0x22, 0x33, 0x44, (uint8_t)suffix};
    uint8_t original_bssid[sizeof(selected_bssid)];
    memcpy(original_bssid, selected_bssid, sizeof(original_bssid));
    assert(evil_twin_start_attack_with_bssid("TargetAP", selected_bssid) == ESP_OK);
    assert(s_has_hotspot_bssid);
    assert(memcmp(s_hotspot_bssid, original_bssid, sizeof(original_bssid) - 1) == 0);
    assert(memcmp(selected_bssid, original_bssid, sizeof(original_bssid)) == 0);
    int delta = (int)s_hotspot_bssid[sizeof(s_hotspot_bssid) - 1] - (int)suffix;
    assert(delta == -1 || delta == 1);
    if (suffix == 0) assert(s_hotspot_bssid[sizeof(s_hotspot_bssid) - 1] == 1);
    if (suffix == UINT8_MAX) assert(s_hotspot_bssid[sizeof(s_hotspot_bssid) - 1] == 0xFE);
    assert(s_deauth_start_calls == 1);
    evil_twin_stop_attack();
  }

  s_hotspot_result = ESP_FAIL;
  size_t uri_count_before_failure = s_uri_count;
  assert(evil_twin_start_attack_with_template_bssid_channel(
             "TargetAP", NULL, target_bssid, 6) == ESP_FAIL);
  assert(s_uri_count == uri_count_before_failure);
  assert(s_deauth_start_calls == 1);
  s_hotspot_result = ESP_OK;

  assert(evil_twin_start_attack("TestAP") == ESP_OK);
  assert(!s_has_hotspot_bssid);
  httpd_handler_t get_root = find_handler("/", HTTP_GET);
  httpd_handler_t post_submit = find_handler("/submit", HTTP_POST);
  httpd_handler_t get_subs = find_handler("/subs", HTTP_GET);

  httpd_req_t req = {.uri = "/", .method = HTTP_GET};
  assert(get_root(&req) == ESP_OK);
  assert(strcmp(s_resp_type, "text/html; charset=utf-8") == 0);
  assert(strcmp(s_resp_body, s_flash_index) == 0);

  req = (httpd_req_t){.uri = "/subs", .method = HTTP_GET};
  assert(get_subs(&req) == ESP_FAIL);
  s_allow_loopback = true;
  req = (httpd_req_t){.uri = "/subs", .method = HTTP_GET};
  assert(get_subs(&req) == ESP_OK);
  assert(strcmp(s_resp_type, "application/json; charset=utf-8") == 0);
  assert(strcmp(s_resp_body, "[]") == 0);

  assert(evil_twin_tmpl_begin_slot(0, SPI_WIFI_EVIL_TWIN_TMPL_INDEX) == ESP_ERR_INVALID_ARG);
  assert(evil_twin_tmpl_begin_slot(65535, SPI_WIFI_EVIL_TWIN_TMPL_INDEX) == ESP_OK);
  assert(evil_twin_tmpl_clear(SPI_WIFI_EVIL_TWIN_TMPL_INDEX) == ESP_OK);
  assert(evil_twin_tmpl_begin_slot(10, 2) == ESP_ERR_INVALID_ARG);

  g_fail_psram = 1;
  assert(evil_twin_tmpl_begin_slot(10, SPI_WIFI_EVIL_TWIN_TMPL_INDEX) == ESP_ERR_NO_MEM);
  g_fail_psram = 0;

  const char *custom_index = "<html>custom-login-\\xc3\\xa7</html>";
  const char *custom_thanks = "<html>custom-obrigado-\\xc3\\xa3</html>";
  assert(evil_twin_tmpl_begin((uint16_t)strlen(custom_index)) == ESP_OK);
  assert(evil_twin_tmpl_chunk((const uint8_t *)custom_index, 10) == ESP_OK);
  assert(evil_twin_tmpl_chunk((const uint8_t *)custom_index + 10,
                              (uint8_t)(strlen(custom_index) - 10)) == ESP_OK);
  assert(evil_twin_tmpl_chunk((const uint8_t *)"x", 1) == ESP_ERR_INVALID_SIZE);

  assert(evil_twin_tmpl_begin_slot((uint16_t)strlen(custom_thanks),
                                   SPI_WIFI_EVIL_TWIN_TMPL_THANKS) == ESP_OK);
  assert(evil_twin_tmpl_chunk((const uint8_t *)custom_thanks,
                              (uint8_t)strlen(custom_thanks)) == ESP_OK);

  req = (httpd_req_t){.uri = "/", .method = HTTP_GET};
  assert(get_root(&req) == ESP_OK);
  assert(strcmp(s_resp_type, "text/html; charset=utf-8") == 0);
  assert(strcmp(s_resp_body, custom_index) == 0);

  const char *body = "first_name=Jo%C3%A3o&last_name=Silva&birth_date=1990-01-01";
  req = (httpd_req_t){.uri = "/submit", .method = HTTP_POST, .content_len = strlen(body), .body = body};
  assert(post_submit(&req) == ESP_OK);
  assert(strcmp(s_resp_type, "text/html; charset=utf-8") == 0);
  assert(strncmp(s_resp_body, custom_thanks, strlen(custom_thanks)) == 0);
  assert(strstr(s_resp_body, "window.close()") != NULL);

  assert(evil_twin_get_submission_count() == 1);

  req = (httpd_req_t){.uri = "/subs", .method = HTTP_GET};
  assert(get_subs(&req) == ESP_OK);
  assert(strcmp(s_resp_type, "application/json; charset=utf-8") == 0);
  assert(strstr(s_resp_body, "\\"first_name\\":\\"Jo") != NULL);
  assert(strstr(s_resp_body, "\\"last_name\\":\\"Silva\\"") != NULL);

  assert(evil_twin_tmpl_clear(SPI_WIFI_EVIL_TWIN_TMPL_THANKS) == ESP_OK);
  req = (httpd_req_t){.uri = "/submit", .method = HTTP_POST, .content_len = strlen(body), .body = body};
  assert(post_submit(&req) == ESP_OK);
  assert(strncmp(s_resp_body, s_flash_thanks, strlen(s_flash_thanks)) == 0);
  assert(strstr(s_resp_body, "window.close()") != NULL);
  assert(evil_twin_get_submission_count() == 2);

  const char *script_template = "<script src=\\\"https://example.com/app.js\\\"></script>";
  assert(evil_twin_tmpl_begin_slot((uint16_t)strlen(script_template),
                                   SPI_WIFI_EVIL_TWIN_TMPL_THANKS) == ESP_OK);
  assert(evil_twin_tmpl_chunk((const uint8_t *)script_template, (uint8_t)strlen(script_template)) ==
         ESP_OK);

  evil_twin_reset_submissions();
  assert(evil_twin_get_submission_count() == 0);
  req = (httpd_req_t){.uri = "/subs", .method = HTTP_GET};
  assert(get_subs(&req) == ESP_OK);
  assert(strcmp(s_resp_body, "[]") == 0);

  evil_twin_stop_attack();
  req = (httpd_req_t){.uri = "/", .method = HTTP_GET};
  assert(get_root(&req) == ESP_OK);
  assert(strcmp(s_resp_body, s_flash_index) == 0);

  return 0;
}
"""


def write_stubs(stub_dir: Path) -> None:
  for rel, content in STUB_HEADERS.items():
    path = stub_dir / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")


class EvilTwinTemplatesTest(unittest.TestCase):
  def test_default_html_assets_are_valid_utf8_and_mirrored(self):
    for name in ("evil_twin_index.html", "evil_twin_thank_you.html"):
      c5_bytes = (C5_HTML_DIR / name).read_bytes()
      p4_bytes = (P4_HTML_DIR / name).read_bytes()
      self.assertEqual(c5_bytes, p4_bytes, f"{name} differs between C5 and P4")
      self.assertLess(len(c5_bytes), 65536)
      text = c5_bytes.decode("utf-8")
      self.assertTrue(text.startswith("<!DOCTYPE html>"), f"{name} must start with doctype")
      self.assertIn('<meta charset="UTF-8">', text)
      self.assertIn('<meta name="viewport"', text)
      self.assertNotIn('"<!DOCTYPE', text)
      self.assertNotIn('</html>";', text)
      self.assertNotIn("\x00", text)
      if "index" in name:
        self.assertIn('action="/submit"', text)
        self.assertIn('method="post"', text)
        self.assertIn('name="password"', text)
        self.assertIn('type="password"', text)
        self.assertNotIn('name="first_name"', text)
        self.assertIn("Conecte-se à rede", text)
      else:
        self.assertIn("Você está conectado à internet.", text)

  def test_spi_protocol_evil_twin_parity(self):
    pattern = re.compile(
        r"^(#define\s+SPI_(?:PROTOCOL_VERSION|WIFI_EVIL_TWIN_(?:TMPL_[A-Z_]+|PAYLOAD_VERSION|BSSID_LEN))\s+.*|"
        r"\s*SPI_ID_WIFI_EVIL_TWIN_[A-Z_]+\s*=.*)$",
        re.MULTILINE,
    )
    p4_lines = [m.group(0).strip() for m in pattern.finditer(P4_PROTO.read_text(encoding="utf-8"))]
    c5_lines = [m.group(0).strip() for m in pattern.finditer(C5_PROTO.read_text(encoding="utf-8"))]
    self.assertEqual(p4_lines, c5_lines)
    self.assertIn("#define SPI_PROTOCOL_VERSION 2", p4_lines)
    self.assertTrue(any("SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR" in line for line in p4_lines))

  def test_submission_body_does_not_use_httpd_stack_for_large_body(self):
    c5_source = C5_EVIL_TWIN.read_text(encoding="utf-8")
    self.assertIn("heap_caps_malloc(expected + 1U", c5_source)
    self.assertNotIn("char buf[POST_BODY_MAX]", c5_source)

  def test_live_scan_selection_uses_shared_portal_path(self):
    ui_source = P4_EVIL_TWIN_UI.read_text(encoding="utf-8")
    p4_source = P4_EVIL_TWIN.read_text(encoding="utf-8")
    c5_source = C5_EVIL_TWIN.read_text(encoding="utf-8")
    dispatcher_source = C5_WIFI_DISPATCHER.read_text(encoding="utf-8")
    wifi_source = C5_WIFI_SERVICE.read_text(encoding="utf-8")

    self.assertIn("wifi_live_scan_ui_set_connect_action(evil_twin_ap_selected, NULL)", ui_source)
    self.assertIn("evil_twin_start_attack_with_bssid_channel(", ui_source)
    self.assertIn("s_is_common_portal ? NULL : s_target_bssid", ui_source)
    self.assertIn("uint8_t target_channel = s_is_common_portal ? 0 : s_target_channel", ui_source)
    self.assertIn('keyboard_open_config(&(keyboard_config_t){.title = "Common Portal AP name"', ui_source)
    self.assertIn("void ui_wifi_common_portal_open(void)", ui_source)
    self.assertIn("build_attack_dashboard", ui_source)
    self.assertNotIn("s_hotspot_clients[index].mac", ui_source)
    self.assertNotIn("s_hotspot_clients[index].rssi", ui_source)
    self.assertIn("evil_twin_get_hotspot_clients", p4_source)
    self.assertIn("s_preview_text", ui_source)
    self.assertIn("SPI_WIFI_EVIL_TWIN_PAYLOAD_VERSION", p4_source)
    self.assertIn("evil_twin_get_hotspot_client_count", p4_source)
    self.assertIn("evil_twin_start_attack_async_with_bssid", dispatcher_source)
    self.assertIn("session_manager_stop_active", c5_source)
    self.assertIn("THANK_YOU_AUTO_CLOSE_SCRIPT", c5_source)
    self.assertIn("window.close()", c5_source)
    self.assertIn('config.max_uri_handlers = HTTP_SERVICE_MAX_URI_HANDLERS',
                  (ROOT / "firmware_c5/components/Service/http_server/http_server_service.c").read_text(
                      encoding="utf-8"))
    self.assertIn("SPI_ID_WIFI_GET_AP_CLIENT_COUNT", dispatcher_source)
    self.assertIn("SPI_ID_WIFI_GET_AP_CLIENTS", dispatcher_source)
    self.assertIn("wifi_service_stop_hotspot();", c5_source)
    self.assertIn("s_hotspot_previous_mode", wifi_source)
    self.assertIn("esp_wifi_set_mode(s_hotspot_previous_mode)", wifi_source)
    self.assertIn("esp_wifi_set_mac(WIFI_IF_AP, bssid)", wifi_source)
    self.assertIn("restore_ap_mac();", wifi_source)
    self.assertIn("HOTSPOT_DRIVER_MAX_CONNECTION", wifi_source)
    self.assertIn("s_hotspot_queue_enabled", wifi_source)
    self.assertIn("record_hotspot_client", wifi_source)
    self.assertIn("esp_wifi_deauth_sta", wifi_source)

  def test_periodic_deauth_is_bound_to_target_portal(self):
    c5_source = C5_EVIL_TWIN.read_text(encoding="utf-8")
    deauther_source = (ROOT / "firmware_c5/components/Applications/wifi/wifi_deauther.c").read_text(
        encoding="utf-8")
    self.assertIn("wifi_deauther_start(&target, WIFI_DEAUTHER_TYPE_AUTO, true)", c5_source)
    self.assertIn("wifi_deauther_stop();", c5_source)
    self.assertRegex(deauther_source, r"#define DEAUTHER_DELAY_MS\s+100")
    self.assertIn("vTaskDelay(pdMS_TO_TICKS(DEAUTHER_DELAY_MS))", deauther_source)
    self.assertIn("xTaskCreatePinnedToCoreWithCaps", deauther_source)
    self.assertIn("vTaskDeleteWithCaps(NULL)", deauther_source)
    self.assertIn("atomic_load(&s_task_alive)", deauther_source)
    self.assertIn("atomic_store(&s_task_alive, false)", deauther_source)
    self.assertIn("uint8_t current_channel = 0", deauther_source)

  def test_p4_evil_twin_c_with_asan(self):
    with tempfile.TemporaryDirectory() as tmp:
      tmp_path = Path(tmp)
      stub_dir = tmp_path / "stubs"
      tmpl_dir = tmp_path / "templates"
      tmpl_dir.mkdir()
      write_stubs(stub_dir)
      harness = tmp_path / "p4_test.c"
      harness.write_text(P4_HARNESS, encoding="utf-8")
      binary = tmp_path / "p4_test"
      cmd = [
          HOST_CC,
          "-std=c11",
          "-Wall",
          "-Wextra",
          "-Werror",
          "-fsanitize=address,undefined",
          "-I",
          str(stub_dir),
          "-I",
          str(ROOT / "firmware_p4/components/Applications/wifi/include"),
          "-I",
          str(ROOT / "firmware_p4/components/Service/storage_api/include"),
          str(P4_EVIL_TWIN),
          str(harness),
          "-o",
          str(binary),
      ]
      subprocess.run(cmd, check=True)
      subprocess.run([str(binary), str(tmpl_dir)], check=True)

  def test_c5_evil_twin_c_with_asan(self):
    with tempfile.TemporaryDirectory() as tmp:
      tmp_path = Path(tmp)
      stub_dir = tmp_path / "stubs"
      write_stubs(stub_dir)
      harness = tmp_path / "c5_test.c"
      harness.write_text(C5_HARNESS, encoding="utf-8")
      binary = tmp_path / "c5_test"
      cmd = [
          HOST_CC,
          "-std=c11",
          "-Wall",
          "-Wextra",
          "-Werror",
          "-fsanitize=address,undefined",
          "-I",
          str(stub_dir),
          "-I",
          str(ROOT / "firmware_c5/components/Applications/wifi/include"),
          str(C5_EVIL_TWIN),
          str(harness),
          "-o",
          str(binary),
      ]
      subprocess.run(cmd, check=True)
      subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
  unittest.main()
