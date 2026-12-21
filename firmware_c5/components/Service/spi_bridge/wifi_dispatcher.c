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

#include "wifi_dispatcher.h"
#include "ethernet_router.h"

#include <string.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

#include <stdatomic.h>

#include "ap_scanner.h"
#include "beacon_spam.h"
#include "client_scanner.h"
#include "deauther_detector.h"
#include "session_manager.h"
#include "evil_twin.h"
#include "grok_wifi.h"
#include "meshtastic_tcp.h"
#include "port_scan.h"
#include "probe_monitor.h"
#include "signal_monitor.h"
#include "spi_bridge.h"
#include "target_scanner.h"
#include "wifi_deauther.h"
#include "wifi_flood.h"
#include "host_web.h"
#include "wifi_service.h"
#include "wifi_host_probe.h"
#include "wifi_udp_scan.h"
#include "wardrive_radio.h"
#include "wifi_sniffer.h"
#include "wifi_quick_scan.h"

static const char *TAG = "WIFI_DISPATCHER";

// Compact scan results for the companion app (SPI_ID_WIFI_APP_SCAN_AP). Built
// from the raw scan once, then served through the generic data pipe.
typedef struct {
  spi_wifi_scan_record_t records[WIFI_SCAN_LIST_SIZE];
  spi_wifi_scan_record_ex_t details[WIFI_SCAN_LIST_SIZE];
  spi_wifi_scan_record_ex_t steps[WIFI_SCAN_LIST_SIZE];
} wifi_dispatcher_scan_storage_t;

static wifi_dispatcher_scan_storage_t *s_scan_storage;

static bool ensure_scan_storage(void) {
  if (s_scan_storage != NULL)
    return true;
  s_scan_storage =
      heap_caps_calloc(1, sizeof(*s_scan_storage), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_scan_storage == NULL) {
    ESP_LOGE(TAG, "Scan results PSRAM allocation failed");
    return false;
  }
  return true;
}
static spi_wifi_scan_config_t s_scan_cfg = {
    .band = SPI_WIFI_BAND_DUAL,
    .passive = 0,
    .dwell_min_ms = 0,
    .dwell_max_ms = 0,
};

static atomic_bool s_step_busy;
static uint8_t s_step_slot;
static spi_wifi_scan_step_status_t s_step_status;

static void scan_step_worker(void) {
  esp_err_t err = wifi_service_scan_step(s_step_slot);
  uint16_t count = err == ESP_OK ? wifi_service_get_ap_count() : 0;
  if (count > WIFI_SCAN_LIST_SIZE)
    count = WIFI_SCAN_LIST_SIZE;
  for (uint16_t i = 0; i < count; i++) {
    const wifi_ap_record_t *ap = wifi_service_get_ap_record(i);
    spi_wifi_scan_record_ex_t *record = &s_scan_storage->steps[i];
    memset(record, 0, sizeof(*record));
    memcpy(record->ssid, ap->ssid, sizeof(record->ssid) - 1);
    memcpy(record->bssid, ap->bssid, sizeof(record->bssid));
    record->rssi = ap->rssi;
    record->channel = ap->primary;
    record->authmode = (uint8_t)ap->authmode;
    record->second = ap->second;
    record->pairwise_cipher = ap->pairwise_cipher;
    record->group_cipher = ap->group_cipher;
    record->phy =
        (ap->phy_11b ? SPI_WIFI_SCAN_PHY_B : 0) | (ap->phy_11g ? SPI_WIFI_SCAN_PHY_G : 0) |
        (ap->phy_11n ? SPI_WIFI_SCAN_PHY_N : 0) | (ap->phy_11ax ? SPI_WIFI_SCAN_PHY_AX : 0) |
        (ap->phy_lr ? SPI_WIFI_SCAN_PHY_LR : 0) | (ap->wps ? SPI_WIFI_SCAN_PHY_WPS : 0) |
        (ap->phy_11a ? SPI_WIFI_SCAN_PHY_A : 0) | (ap->phy_11ac ? SPI_WIFI_SCAN_PHY_AC : 0);
    memcpy(record->country, ap->country.cc, sizeof(record->country));
  }
  s_step_status = (spi_wifi_scan_step_status_t){.error = (uint32_t)err, .count = count};
  atomic_store(&s_step_busy, false);
}

// Port scan runs on the shared async runner so the SPI bridge (and the UI/app
// link it carries) never blocks for the seconds-to-minutes a sweep can take.
// The handler parses the request into s_port_scan_req and kicks the runner; the
// runner does the blocking scan, then publishes results via the generic data
// pipe. Callers poll SPI_ID_WIFI_SCAN_STATUS (the shared async-scan busy flag)
// and fetch results once it clears.
#define PORT_SCAN_MAX_RESULTS   32
#define PORT_SCAN_PORT_LIST_MAX 128 // fits a common-ports list within one SPI frame

typedef enum {
  PORT_SCAN_KIND_TARGET_RANGE,
  PORT_SCAN_KIND_TARGET_LIST,
  PORT_SCAN_KIND_NET_RANGE,
  PORT_SCAN_KIND_NET_LIST,
  PORT_SCAN_KIND_CIDR_RANGE,
  PORT_SCAN_KIND_CIDR_LIST,
} port_scan_kind_t;

typedef struct {
  port_scan_kind_t kind;
  char ip[16];
  char end_ip[16];
  uint8_t cidr;
  int start_port;
  int end_port;
  int ports[PORT_SCAN_PORT_LIST_MAX];
  int list_size;
  int max_results;
} port_scan_dispatch_req_t;

static portMUX_TYPE s_udp_lock = portMUX_INITIALIZER_UNLOCKED;
static spi_wifi_udp_scan_status_t s_udp_status;

static portMUX_TYPE s_probe_lock = portMUX_INITIALIZER_UNLOCKED;
static spi_wifi_host_probe_status_t s_probe_status;
static char s_probe_ip[SPI_WIFI_HOST_PROBE_IP_LENGTH];
static spi_wifi_host_probe_batch_req_t s_probe_batch_req;
static spi_wifi_host_probe_batch_status_t s_probe_batch_status;
_Static_assert(SPI_WIFI_HOST_PROBE_BATCH_MAX == WIFI_HOST_PROBE_MAX_HOSTS,
               "Probe batch capacity must match the wire contract");

static port_scan_dispatch_req_t s_port_scan_req;
static port_scan_result_t s_port_scan_raw[PORT_SCAN_MAX_RESULTS];
static spi_port_scan_result_t s_port_scan_records[PORT_SCAN_MAX_RESULTS];
static uint16_t s_port_scan_count; // live count served by the dynamic data pipe

#define WIFI_SSID_MAX_LEN         32
#define WIFI_PASSWORD_MAX_LEN     64
#define WIFI_IP_ADDR_MAX_LEN      15
#define WIFI_DEAUTHER_MIN_PAYLOAD 13
#define WIFI_FLOOD_MIN_PAYLOAD    7
#define WIFI_ASSOC_MIN_PAYLOAD    8
#define WIFI_DEAUTH_FRAME_MIN     8
#define WIFI_TARGET_MIN_PAYLOAD   7
#define WIFI_SIGNAL_MON_MIN_LEN   7
#define WIFI_SNIFFER_STREAM_MIN   3
#define WIFI_EVIL_TWIN_TMPL_MIN   2
#define WIFI_PATH_MAX_LEN         257
#define WIFI_SSID_BUF_LEN         33
#define WIFI_PASS_BUF_LEN         65
#define WIFI_TEMPLATE_PATH_LEN    128
#define WIFI_MAC_LEN              6
#define WIFI_CLIENT_SCAN_TIMEOUT  17000
#define CLIENT_SCAN_POLL_DELAY_MS 100
#define WIFI_FLOOD_TYPE_AUTH      0
#define WIFI_FLOOD_TYPE_ASSOC     1
#define WIFI_FLOOD_TYPE_PROBE     2

static void promisc_noop_cb(void *buf, wifi_promiscuous_pkt_type_t type);

// Session kill callbacks: invoked when watchdog times out a session.
static void killed_deauther(spi_id_t id) {
  (void)id;
  wifi_deauther_stop();
}
static void killed_flood(spi_id_t id) {
  (void)id;
  wifi_flood_stop();
}
static void killed_evil_twin(spi_id_t id) {
  (void)id;
  evil_twin_stop_attack();
}
static void killed_beacon_spam(spi_id_t id) {
  (void)id;
  beacon_spam_stop();
}
static void killed_deauth_det(spi_id_t id) {
  (void)id;
  deauther_detector_stop();
}
static void killed_probe_mon(spi_id_t id) {
  (void)id;
  probe_monitor_stop();
}
static void killed_signal_mon(spi_id_t id) {
  (void)id;
  signal_monitor_stop();
}

// Helper: after a successful op start, open a session and write the response.
static spi_status_t open_session(spi_id_t op_id,
                                 session_kill_cb_t kill_cb,
                                 uint8_t *out_resp_payload,
                                 uint8_t *out_resp_len,
                                 void (*rollback_stop)(void)) {
  uint32_t sid = session_manager_start(op_id, kill_cb);
  if (sid == SPI_SESSION_INVALID_ID) {
    if (rollback_stop != NULL)
      rollback_stop();
    return SPI_STATUS_ERROR;
  }
  spi_session_resp_t resp = {.session_id = sid};
  memcpy(out_resp_payload, &resp, sizeof(resp));
  *out_resp_len = sizeof(resp);
  return SPI_STATUS_OK;
}

// Scan work functions run by the shared async runner (spi_bridge_async_scan_start).
// Each does the blocking scan and provides the results; the SPI handler returns
// immediately so the bridge stays free.
static void scan_fn_wifi_scan(void) {
  wifi_service_scan_ex(
      s_scan_cfg.band, s_scan_cfg.passive != 0, s_scan_cfg.dwell_min_ms, s_scan_cfg.dwell_max_ms);
  spi_bridge_provide_results(
      wifi_service_get_ap_record(0), wifi_service_get_ap_count(), sizeof(wifi_ap_record_t));
}

static void scan_fn_app_ap(void) {
  wifi_service_scan();
  uint16_t count = wifi_service_get_ap_count();
  if (count > WIFI_SCAN_LIST_SIZE)
    count = WIFI_SCAN_LIST_SIZE;
  for (uint16_t i = 0; i < count; i++) {
    spi_wifi_scan_record_t *rec = &s_scan_storage->records[i];
    memset(rec, 0, sizeof(*rec));
    const wifi_ap_record_t *ap = wifi_service_get_ap_record(i);
    if (ap == NULL)
      continue;
    memcpy(rec->bssid, ap->bssid, sizeof(rec->bssid));
    rec->rssi = ap->rssi;
    rec->channel = ap->primary;
    rec->authmode = (uint8_t)ap->authmode;
    size_t j = 0;
    for (; j < sizeof(rec->ssid) - 1 && ap->ssid[j] != '\0'; j++) {
      uint8_t c = ap->ssid[j];
      rec->ssid[j] = (c < 0x20 || c > 0x7E) ? '?' : c;
    }
    rec->ssid[j] = '\0';
  }
  spi_bridge_provide_results(s_scan_storage->records, count, sizeof(spi_wifi_scan_record_t));
}

static void scan_fn_app_ap_detail(void) {
  wifi_service_scan();
  uint16_t count = wifi_service_get_ap_count();
  if (count > WIFI_SCAN_LIST_SIZE)
    count = WIFI_SCAN_LIST_SIZE;
  for (uint16_t i = 0; i < count; i++) {
    spi_wifi_scan_record_ex_t *rec = &s_scan_storage->details[i];
    memset(rec, 0, sizeof(*rec));
    const wifi_ap_record_t *ap = wifi_service_get_ap_record(i);
    if (ap == NULL)
      continue;
    memcpy(rec->bssid, ap->bssid, sizeof(rec->bssid));
    rec->rssi = ap->rssi;
    rec->channel = ap->primary;
    rec->second = (uint8_t)ap->second;
    rec->authmode = (uint8_t)ap->authmode;
    rec->pairwise_cipher = (uint8_t)ap->pairwise_cipher;
    rec->group_cipher = (uint8_t)ap->group_cipher;
    rec->phy =
        (uint8_t)((ap->phy_11b ? 0x01 : 0) | (ap->phy_11g ? 0x02 : 0) | (ap->phy_11n ? 0x04 : 0) |
                  (ap->phy_11ax ? 0x08 : 0) | (ap->phy_lr ? 0x10 : 0) | (ap->wps ? 0x20 : 0));
    memcpy(rec->country, ap->country.cc, sizeof(rec->country));
    size_t j = 0;
    for (; j < sizeof(rec->ssid) - 1 && ap->ssid[j] != '\0'; j++) {
      uint8_t c = ap->ssid[j];
      rec->ssid[j] = (c < 0x20 || c > 0x7E) ? '?' : c;
    }
    rec->ssid[j] = '\0';
  }
  spi_bridge_provide_results(s_scan_storage->details, count, sizeof(spi_wifi_scan_record_ex_t));
}

static spi_status_t start_ap_scan(bool extended) {
  if (session_manager_is_active() || spi_bridge_async_scan_busy() || atomic_load(&s_step_busy))
    return SPI_STATUS_BUSY;
  if (!ensure_scan_storage())
    return SPI_STATUS_ERROR;
  return spi_bridge_async_scan_start(extended ? scan_fn_app_ap_detail : scan_fn_app_ap)
             ? SPI_STATUS_OK
             : SPI_STATUS_BUSY;
}

static void scan_fn_app_client(void) {
  if (!client_scanner_start())
    return;
  const TickType_t start = xTaskGetTickCount();
  const TickType_t timeout = pdMS_TO_TICKS(WIFI_CLIENT_SCAN_TIMEOUT);
  uint16_t count = 0;
  client_scanner_record_t *results = NULL;
  while ((results = client_scanner_get_results(&count)) == NULL) {
    if ((xTaskGetTickCount() - start) > timeout)
      return;
    vTaskDelay(pdMS_TO_TICKS(CLIENT_SCAN_POLL_DELAY_MS));
  }
  spi_bridge_provide_results(results, count, sizeof(client_scanner_record_t));
}

// Async runner body: run the scan captured in s_port_scan_req, convert the raw
// results to the wire record, and publish them through the data pipe.
// Live-publish each open port the instant it is found: convert the raw hit to
// the wire record and bump the count the data pipe exposes. A full sweep can run
// for minutes, so publishing only at the end would let the caller's poll time
// out and return nothing; with live publishing the P4 can fetch whatever has
// been found so far at any point.
static void port_scan_hit(const port_scan_result_t *hit, void *ctx) {
  (void)ctx;
  if (s_port_scan_count >= PORT_SCAN_MAX_RESULTS)
    return;
  spi_port_scan_result_t *dst = &s_port_scan_records[s_port_scan_count];
  memset(dst, 0, sizeof(*dst));
  strncpy(dst->ip_str, hit->ip_str, sizeof(dst->ip_str) - 1);
  dst->port = (uint16_t)hit->port;
  dst->protocol = (uint8_t)hit->protocol;
  dst->status = (uint8_t)hit->status;
  strncpy(dst->banner, hit->banner, sizeof(dst->banner) - 1);
  s_port_scan_count++; // bump last: the P4 only reads indices below the count
}

static void udp_scan_hit(const wifi_udp_scan_result_t *result, void *context) {
  (void)context;
  port_scan_result_t hit = {.port = result->port,
                            .protocol = PORT_SCAN_PROTO_UDP,
                            .status = result->status == WIFI_UDP_SCAN_OPEN ? PORT_SCAN_STATUS_OPEN
                                      : result->status == WIFI_UDP_SCAN_FILTERED
                                          ? PORT_SCAN_STATUS_FILTERED
                                          : PORT_SCAN_STATUS_OPEN_FILTERED};
  memcpy(hit.ip_str, s_port_scan_req.ip, sizeof(hit.ip_str));
  memcpy(hit.banner, result->banner, sizeof(hit.banner));
  port_scan_hit(&hit, NULL);
}

static void udp_scan_worker(void) {
  const wifi_udp_scan_request_t request = {.ip = s_port_scan_req.ip,
                                           .ports = s_port_scan_req.ports,
                                           .count = s_port_scan_req.list_size,
                                           .on_result = udp_scan_hit};
  esp_err_t error = wifi_udp_scan_run(&request);
  // Log after socket cleanup so UART output cannot shorten probe reply windows.
  for (uint16_t i = 0; i < s_port_scan_count; ++i) {
    const spi_port_scan_result_t *result = &s_port_scan_records[i];
    const char *state = result->status == PORT_SCAN_STATUS_OPEN       ? "OPEN"
                        : result->status == PORT_SCAN_STATUS_FILTERED ? "FILTERED"
                                                                      : "OPEN|FILTERED";
    const char *detail = result->banner;
    if (detail[0] == '\0') {
      detail = result->status == PORT_SCAN_STATUS_OPEN       ? "(Without Banner)"
               : result->status == PORT_SCAN_STATUS_FILTERED ? "ICMP destination unreachable"
                                                             : "No UDP reply";
    }
    ESP_LOGI(
        TAG, "HIT: %s:%u [UDP] %s | %s", result->ip_str, (unsigned)result->port, state, detail);
  }
  portENTER_CRITICAL(&s_udp_lock);
  s_udp_status = (spi_wifi_udp_scan_status_t){.error = (uint32_t)error};
  portEXIT_CRITICAL(&s_udp_lock);
}

static void host_probe_worker(void) {
  bool is_reachable = false;
  esp_err_t error = wifi_host_probe_run(s_probe_ip, &is_reachable);
  portENTER_CRITICAL(&s_probe_lock);
  s_probe_status =
      (spi_wifi_host_probe_status_t){.error = (uint32_t)error, .is_reachable = is_reachable};
  portEXIT_CRITICAL(&s_probe_lock);
}

static void host_probe_batch_worker(void) {
  uint16_t reachable = 0;
  esp_err_t error =
      wifi_host_probe_run_batch(s_probe_batch_req.first_ip, s_probe_batch_req.count, &reachable);
  portENTER_CRITICAL(&s_probe_lock);
  s_probe_batch_status.error = (uint32_t)error;
  s_probe_batch_status.reachable_mask = reachable;
  s_probe_batch_status.is_running = 0;
  portEXIT_CRITICAL(&s_probe_lock);
}

static void scan_fn_port_scan(void) {
  const port_scan_dispatch_req_t *r = &s_port_scan_req;
  switch (r->kind) {
    case PORT_SCAN_KIND_TARGET_RANGE:
      port_scan_target_range(r->ip, r->start_port, r->end_port, s_port_scan_raw, r->max_results);
      break;
    case PORT_SCAN_KIND_TARGET_LIST:
      port_scan_target_list(r->ip, r->ports, r->list_size, s_port_scan_raw, r->max_results);
      break;
    case PORT_SCAN_KIND_NET_RANGE:
      port_scan_network_range_using_port_range(
          r->ip, r->end_ip, r->start_port, r->end_port, s_port_scan_raw, r->max_results);
      break;
    case PORT_SCAN_KIND_NET_LIST:
      port_scan_network_range_using_port_list(
          r->ip, r->end_ip, r->ports, r->list_size, s_port_scan_raw, r->max_results);
      break;
    case PORT_SCAN_KIND_CIDR_RANGE:
      port_scan_cidr_using_port_range(
          r->ip, r->cidr, r->start_port, r->end_port, s_port_scan_raw, r->max_results);
      break;
    case PORT_SCAN_KIND_CIDR_LIST:
      port_scan_cidr_using_port_list(
          r->ip, r->cidr, r->ports, r->list_size, s_port_scan_raw, r->max_results);
      break;
  }
  // Results were published live via port_scan_hit; nothing to do at the end.
}

// Kick the port scan off on the shared async runner. Rejects if a scan (AP,
// client, or port) is already running. Publishes results through the dynamic
// data pipe so the P4 can read partial results while the sweep is still running.
static spi_status_t start_port_scan(void) {
  if (spi_bridge_async_scan_busy())
    return SPI_STATUS_BUSY;
  s_port_scan_count = 0;
  port_scan_reset_abort();
  port_scan_set_hit_cb(port_scan_hit, NULL);
  spi_bridge_provide_results_dynamic(
      s_port_scan_records, &s_port_scan_count, sizeof(spi_port_scan_result_t));
  return spi_bridge_async_scan_start(scan_fn_port_scan) ? SPI_STATUS_OK : SPI_STATUS_BUSY;
}

// Parse a packed port list: [max_results u16][count u16][ports u16 * count].
// Returns false if the payload is malformed. Clamps count to the static cap.
static bool parse_port_list(const uint8_t *p, uint8_t len, size_t offset) {
  if (len < offset + 4)
    return false;
  uint16_t max_res = (uint16_t)(p[offset] | (p[offset + 1] << 8));
  uint16_t count = (uint16_t)(p[offset + 2] | (p[offset + 3] << 8));
  offset += 4;
  if (count > PORT_SCAN_PORT_LIST_MAX)
    count = PORT_SCAN_PORT_LIST_MAX;
  if (len < offset + (size_t)count * 2)
    return false;
  for (uint16_t i = 0; i < count; i++) {
    s_port_scan_req.ports[i] = (uint16_t)(p[offset] | (p[offset + 1] << 8));
    offset += 2;
  }
  s_port_scan_req.list_size = count;
  s_port_scan_req.max_results =
      (max_res == 0 || max_res > PORT_SCAN_MAX_RESULTS) ? PORT_SCAN_MAX_RESULTS : max_res;
  return true;
}

#define WIFI_AP_STATUS_BYTES       38U
#define WIFI_AP_STATUS_VERSION     1U
#define WIFI_AP_STATUS_SSID_OFFSET 6U

static spi_status_t get_ap_status(uint8_t *out_payload, uint8_t *out_length) {
  wifi_config_t *config = heap_caps_calloc(1, sizeof(*config), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (config == NULL) {
    ESP_LOGE(TAG, "Cannot allocate hotspot status");
    return SPI_STATUS_ERROR;
  }
  esp_err_t error = esp_wifi_get_config(WIFI_IF_AP, config);
  if (error != ESP_OK) {
    free(config);
    return SPI_STATUS_ERROR;
  }
  size_t length = config->ap.ssid_len;
  if (length == 0)
    length = strnlen((const char *)config->ap.ssid, sizeof(config->ap.ssid));
  if (length > sizeof(config->ap.ssid)) {
    free(config);
    return SPI_STATUS_ERROR;
  }
  memset(out_payload, 0, WIFI_AP_STATUS_BYTES);
  out_payload[0] = WIFI_AP_STATUS_VERSION;
  out_payload[1] = (uint8_t)length;
  out_payload[2] = config->ap.channel;
  out_payload[3] = (uint8_t)config->ap.authmode;
  out_payload[4] = config->ap.max_connection;
  out_payload[5] = config->ap.ssid_hidden != 0;
  memcpy(out_payload + WIFI_AP_STATUS_SSID_OFFSET, config->ap.ssid, length);
  *out_length = WIFI_AP_STATUS_BYTES;
  free(config);
  return SPI_STATUS_OK;
}

static int clamp_max_results(uint16_t requested) {
  if (requested == 0 || requested > PORT_SCAN_MAX_RESULTS)
    return PORT_SCAN_MAX_RESULTS;
  return requested;
}

typedef struct {
  uint8_t *payload;
  uint8_t length;
} wifi_dispatcher_region_response_t;

static spi_status_t region_command(spi_id_t id,
                                   const uint8_t *payload,
                                   uint8_t length,
                                   wifi_dispatcher_region_response_t *response) {
  uint8_t *out = response->payload;
  uint8_t *out_length = &response->length;
  *out_length = 0;
  if (id == SPI_ID_WIFI_REGION_LIST) {
    if (payload == NULL || length != 1 || payload[0] >= WIFI_REGION_COUNT)
      return SPI_STATUS_INVALID_ARG;
    uint8_t index = payload[0], count = 0, offset = SPI_WIFI_REGION_LIST_HEADER;
    out[0] = SPI_WIFI_REGION_VERSION;
    out[1] = WIFI_REGION_COUNT;
    while (index < WIFI_REGION_COUNT && count < SPI_WIFI_REGION_PAGE_SIZE) {
      size_t name_length = strlen(WIFI_REGIONS[index].name);
      if (name_length > SPI_WIFI_REGION_NAME_MAX)
        return SPI_STATUS_ERROR;
      memcpy(out + offset, WIFI_REGIONS[index].code, WIFI_REGION_CODE_BYTES);
      offset += WIFI_REGION_CODE_BYTES;
      out[offset++] = (uint8_t)name_length;
      memcpy(out + offset, WIFI_REGIONS[index].name, name_length);
      offset += (uint8_t)name_length;
      ++index;
      ++count;
    }
    out[2] = count;
    *out_length = offset;
    return SPI_STATUS_OK;
  }
  wifi_region_state_t state = {0};
  esp_err_t error;
  if (id == SPI_ID_WIFI_REGION_GET) {
    if (length != 0)
      return SPI_STATUS_INVALID_ARG;
    error = wifi_service_get_region(&state);
  } else if (id == SPI_ID_WIFI_REGION_SET) {
    if (payload == NULL || length != WIFI_REGION_CODE_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (spi_bridge_async_scan_busy() || session_manager_is_active() || atomic_load(&s_step_busy))
      return SPI_STATUS_BUSY;
    char code[WIFI_REGION_CODE_SIZE] = {0};
    memcpy(code, payload, WIFI_REGION_CODE_BYTES);
    error = wifi_service_set_region(code, &state);
  } else {
    return SPI_STATUS_UNSUPPORTED;
  }
  if (error != ESP_OK)
    return error == ESP_ERR_INVALID_ARG                                 ? SPI_STATUS_INVALID_ARG
           : error == ESP_ERR_INVALID_STATE || error == ESP_ERR_TIMEOUT ? SPI_STATUS_BUSY
                                                                        : SPI_STATUS_ERROR;
  spi_wifi_region_t reply = {.version = SPI_WIFI_REGION_VERSION,
                             .policy = state.is_auto ? 0 : 1,
                             .first_channel = state.first_channel,
                             .channel_count = state.channel_count,
                             .channel_mask = state.channel_mask};
  memcpy(reply.country, state.code, WIFI_REGION_CODE_BYTES);
  memcpy(out, &reply, sizeof(reply));
  *out_length = sizeof(reply);
  return SPI_STATUS_OK;
}

spi_status_t wifi_dispatcher_execute(spi_id_t id,
                                     const uint8_t *payload,
                                     uint8_t len,
                                     uint8_t *out_resp_payload,
                                     uint8_t *out_resp_len) {
  (void)TAG;
  *out_resp_len = 0;
  if (!host_web_wifi_command_allowed(id))
    return SPI_STATUS_BUSY;
  if (ethernet_router_is_active())
    return SPI_STATUS_BUSY;

  // Voice owns the current STA channel while its TLS worker is alive. Do not
  // retune it for scans/captures or replace its network behind the user's back.
  // Explicit Wi-Fi stop/disconnect remains available and closes voice first.
  if (grok_wifi_is_active()) {
    if (id == SPI_ID_WIFI_STOP || id == SPI_ID_WIFI_DISCONNECT) {
      grok_wifi_stop();
    } else if (id != SPI_ID_WIFI_GET_STA_INFO && id != SPI_ID_WIFI_SCAN_STATUS) {
      return SPI_STATUS_BUSY;
    }
  }

  spi_wifi_quick_status_t quick_status;
  if (wifi_quick_scan_get_status(&quick_status) == ESP_OK &&
      quick_status.state == SPI_WIFI_QUICK_RUNNING && id != SPI_ID_WIFI_QUICK_STATUS &&
      id != SPI_ID_WIFI_QUICK_STOP) {
    return SPI_STATUS_BUSY;
  }

  if (((id >= SPI_ID_WIFI_PORT_SCAN_TARGET_RANGE && id <= SPI_ID_WIFI_PORT_SCAN_CIDR) ||
       id == SPI_ID_WIFI_HOST_PROBE_START || id == SPI_ID_WIFI_HOST_PROBE_BATCH_START ||
       id == SPI_ID_WIFI_UDP_SCAN_START) &&
      (spi_bridge_async_scan_busy() || session_manager_is_active() || atomic_load(&s_step_busy)))
    return SPI_STATUS_BUSY;

  switch (id) {
    case SPI_ID_WIFI_WARD_SCAN:
    case SPI_ID_WIFI_WARD_STATUS:
    case SPI_ID_WIFI_WARD_RECORD:
      return wardrive_radio_command(id, payload, len, out_resp_payload, out_resp_len);

    case SPI_ID_WIFI_SCAN_STEP:
      if (len != sizeof(s_step_slot) || payload[0] >= SPI_WIFI_SCAN_SLOT_COUNT)
        return SPI_STATUS_INVALID_ARG;
      if (spi_bridge_async_scan_busy() || session_manager_is_active() || atomic_load(&s_step_busy))
        return SPI_STATUS_BUSY;
      if (!ensure_scan_storage())
        return SPI_STATUS_ERROR;
      s_step_slot = payload[0];
      atomic_store(&s_step_busy, true);
      if (!spi_bridge_async_scan_start(scan_step_worker)) {
        atomic_store(&s_step_busy, false);
        return SPI_STATUS_BUSY;
      }
      return SPI_STATUS_OK;
    case SPI_ID_WIFI_SCAN_STEP_STATUS: {
      spi_wifi_scan_step_status_t status = {.busy = 1};
      if (!atomic_load(&s_step_busy) && !spi_bridge_async_scan_busy())
        status = s_step_status;
      memcpy(out_resp_payload, &status, sizeof(status));
      *out_resp_len = sizeof(status);
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_SCAN_STEP_RECORD: {
      uint16_t index;
      bool extended = len == sizeof(spi_wifi_scan_detail_request_t);
      if (len != sizeof(index) && !extended)
        return SPI_STATUS_INVALID_ARG;
      if (extended && payload[sizeof(index)] != SPI_WIFI_SCAN_DETAIL_VERSION)
        return SPI_STATUS_INVALID_ARG;
      memcpy(&index, payload, sizeof(index));
      if (atomic_load(&s_step_busy))
        return SPI_STATUS_BUSY;
      if (index >= s_step_status.count)
        return SPI_STATUS_INVALID_ARG;
      const spi_wifi_scan_record_ex_t *record = &s_scan_storage->steps[index];
      if (extended) {
        memcpy(out_resp_payload, record, sizeof(*record));
        *out_resp_len = sizeof(*record);
      } else {
        spi_wifi_scan_record_t compact = {
            .rssi = record->rssi, .channel = record->channel, .authmode = record->authmode};
        memcpy(compact.bssid, record->bssid, sizeof(compact.bssid));
        memcpy(compact.ssid, record->ssid, sizeof(compact.ssid));
        memcpy(out_resp_payload, &compact, sizeof(compact));
        *out_resp_len = sizeof(compact);
      }
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_QUICK_START: {
      if (len != 0 && len != sizeof(spi_wifi_quick_config_t)) {
        return SPI_STATUS_INVALID_ARG;
      }
      if (spi_bridge_async_scan_busy() || session_manager_is_active()) {
        return SPI_STATUS_BUSY;
      }
      spi_wifi_quick_config_t config;
      if (len != 0) {
        memcpy(&config, payload, sizeof(config));
      }
      esp_err_t err = wifi_quick_scan_start(len == 0 ? NULL : &config);
      return err == ESP_OK                  ? SPI_STATUS_OK
             : err == ESP_ERR_INVALID_ARG   ? SPI_STATUS_INVALID_ARG
             : err == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY
                                            : SPI_STATUS_ERROR;
    }
    case SPI_ID_WIFI_QUICK_STATUS: {
      spi_wifi_quick_status_t status;
      if (wifi_quick_scan_get_status(&status) != ESP_OK) {
        return SPI_STATUS_ERROR;
      }
      memcpy(out_resp_payload, &status, sizeof(status));
      *out_resp_len = sizeof(status);
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_QUICK_STOP:
      return wifi_quick_scan_stop() == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    case SPI_ID_WIFI_QUICK_RECORD: {
      if (len != sizeof(spi_wifi_quick_record_req_t)) {
        return SPI_STATUS_INVALID_ARG;
      }
      spi_wifi_quick_record_req_t request;
      memcpy(&request, payload, sizeof(request));
      if (request.include_authorized > 1) {
        return SPI_STATUS_INVALID_ARG;
      }
      spi_wifi_quick_record_t record;
      esp_err_t err =
          wifi_quick_scan_get_record(request.index, request.include_authorized, &record);
      if (err != ESP_OK) {
        return err == ESP_ERR_NOT_FOUND ? SPI_STATUS_INVALID_ARG : SPI_STATUS_ERROR;
      }
      memcpy(out_resp_payload, &record, sizeof(record));
      *out_resp_len = sizeof(record);
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_QUICK_WHITELIST: {
      if (len != sizeof(spi_wifi_quick_whitelist_req_t)) {
        return SPI_STATUS_INVALID_ARG;
      }
      spi_wifi_quick_whitelist_req_t request;
      memcpy(&request, payload, sizeof(request));
      if (request.is_authorized > 1) {
        return SPI_STATUS_INVALID_ARG;
      }
      esp_err_t err = wifi_quick_scan_set_authorized(request.mac, request.is_authorized);
      return err == ESP_OK                ? SPI_STATUS_OK
             : err == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG
                                          : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SCAN:
      if (session_manager_is_active() || spi_bridge_async_scan_busy() || atomic_load(&s_step_busy))
        return SPI_STATUS_BUSY;
      s_scan_cfg = (spi_wifi_scan_config_t){
          .band = SPI_WIFI_BAND_DUAL,
          .passive = 0,
          .dwell_min_ms = 0,
          .dwell_max_ms = 0,
      };
      if (len >= sizeof(spi_wifi_scan_config_t))
        memcpy(&s_scan_cfg, payload, sizeof(s_scan_cfg));
      if (s_scan_cfg.band > SPI_WIFI_BAND_5G)
        return SPI_STATUS_INVALID_ARG;
      return spi_bridge_async_scan_start(scan_fn_wifi_scan) ? SPI_STATUS_OK : SPI_STATUS_BUSY;

    case SPI_ID_WIFI_SAVED_FORGET: {
      if (payload == NULL || len == 0 || len >= WIFI_SERVICE_SAVED_SSID_BYTES ||
          memchr(payload, 0, len) != NULL)
        return SPI_STATUS_INVALID_ARG;
      char ssid[WIFI_SERVICE_SAVED_SSID_BYTES] = {0};
      memcpy(ssid, payload, len);
      uint32_t ticket;
      esp_err_t error = wifi_service_forget_known_network(ssid, &ticket);
      if (error != ESP_OK)
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      memcpy(out_resp_payload, &ticket, sizeof(ticket));
      *out_resp_len = sizeof(ticket);
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_SAVED_FORGET_STATUS: {
      if (payload == NULL || len != sizeof(uint32_t))
        return SPI_STATUS_INVALID_ARG;
      uint32_t ticket;
      memcpy(&ticket, payload, sizeof(ticket));
      bool pending;
      esp_err_t result;
      esp_err_t error = wifi_service_known_forget_status(ticket, &pending, &result);
      if (error != ESP_OK)
        return error == ESP_ERR_NOT_FOUND ? SPI_STATUS_NOT_FOUND : SPI_STATUS_INVALID_ARG;
      out_resp_payload[0] = pending;
      memcpy(out_resp_payload + 1, &result, sizeof(result));
      *out_resp_len = 1 + sizeof(result);
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_SAVED_LIST: {
      if (payload == NULL || len != sizeof(uint16_t))
        return SPI_STATUS_INVALID_ARG;
      uint16_t offset;
      memcpy(&offset, payload, sizeof(offset));
      char names[WIFI_SERVICE_SAVED_PAGE_SIZE][WIFI_SERVICE_SAVED_SSID_BYTES];
      uint8_t count = 0;
      bool more = false;
      esp_err_t error = wifi_service_list_known_networks(offset, names, &count, &more);
      if (error != ESP_OK)
        return SPI_STATUS_ERROR;
      out_resp_payload[0] = more;
      out_resp_payload[1] = count;
      memcpy(out_resp_payload + 2, names, count * WIFI_SERVICE_SAVED_SSID_BYTES);
      *out_resp_len = 2 + count * WIFI_SERVICE_SAVED_SSID_BYTES;
      return SPI_STATUS_OK;
    }
    case SPI_ID_WIFI_SCAN_STATUS:
      out_resp_payload[0] = spi_bridge_async_scan_busy() ? 1 : 0;
      *out_resp_len = 1;
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_CONNECT: {
      if (len != WIFI_SSID_MAX_LEN && len != sizeof(spi_wifi_connect_t))
        return SPI_STATUS_INVALID_ARG;
      char ssid[WIFI_SSID_BUF_LEN] = {0};
      char pass[WIFI_PASS_BUF_LEN] = {0};
      memcpy(ssid, payload, WIFI_SSID_MAX_LEN);
      if (len > WIFI_SSID_MAX_LEN)
        memcpy(pass, payload + WIFI_SSID_MAX_LEN, len - WIFI_SSID_MAX_LEN);
      esp_err_t err = wifi_service_connect_to_ap(ssid, len == WIFI_SSID_MAX_LEN ? NULL : pass);
      if (err == ESP_ERR_NOT_FOUND)
        return SPI_STATUS_NOT_FOUND;
      if (err == ESP_ERR_INVALID_ARG)
        return SPI_STATUS_INVALID_ARG;
      return err == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_DISCONNECT:
      esp_wifi_disconnect();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_GET_STA_INFO: {
      const char *ssid = wifi_service_get_connected_ssid();
      if (ssid != NULL) {
        strncpy((char *)out_resp_payload, ssid, WIFI_SSID_MAX_LEN);
        *out_resp_len = WIFI_SSID_MAX_LEN;
        return SPI_STATUS_OK;
      }
      return SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SET_AP: {
      if (len == 0)
        return SPI_STATUS_INVALID_ARG;
      char ssid[WIFI_SSID_BUF_LEN] = {0};
      uint8_t copy_len = (len > WIFI_SSID_MAX_LEN) ? WIFI_SSID_MAX_LEN : len;
      memcpy(ssid, payload, copy_len);
      return (wifi_service_set_ap_ssid(ssid) == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_START:
      wifi_service_start();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_STOP:
      wifi_service_stop();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_SAVE_AP_CONFIG: {
      if (len < sizeof(spi_wifi_ap_config_t))
        return SPI_STATUS_INVALID_ARG;
      if (spi_bridge_async_scan_busy() || session_manager_is_active())
        return SPI_STATUS_BUSY;
      const spi_wifi_ap_config_t *cfg = (const spi_wifi_ap_config_t *)payload;
      char ssid[sizeof(cfg->ssid) + 1] = {0};
      char password[sizeof(cfg->password) + 1] = {0};
      char ip_addr[sizeof(cfg->ip_addr)] = {0};
      memcpy(ssid, cfg->ssid, sizeof(cfg->ssid));
      memcpy(password, cfg->password, sizeof(cfg->password));
      memcpy(ip_addr, cfg->ip_addr, sizeof(ip_addr) - 1);
      return (wifi_service_save_ap_config(ssid, password, cfg->max_conn, ip_addr, cfg->enabled) ==
              ESP_OK)
                 ? SPI_STATUS_OK
                 : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SET_ENABLED:
      if (spi_bridge_async_scan_busy() || session_manager_is_active())
        return SPI_STATUS_BUSY;
      if (len < 1)
        return SPI_STATUS_INVALID_ARG;
      return (wifi_service_set_enabled(payload[0] ? true : false) == ESP_OK) ? SPI_STATUS_OK
                                                                             : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_SET_AP_PASSWORD: {
      if (len == 0)
        return SPI_STATUS_INVALID_ARG;
      char pass[WIFI_PASS_BUF_LEN] = {0};
      uint8_t copy_len = (len > WIFI_PASSWORD_MAX_LEN) ? WIFI_PASSWORD_MAX_LEN : len;
      memcpy(pass, payload, copy_len);
      return (wifi_service_set_ap_password(pass) == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SET_AP_MAX_CONN:
      if (len < 1)
        return SPI_STATUS_INVALID_ARG;
      return (wifi_service_set_ap_max_conn(payload[0]) == ESP_OK) ? SPI_STATUS_OK
                                                                  : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_SET_AP_IP: {
      if (len == 0)
        return SPI_STATUS_INVALID_ARG;
      char ip_addr[16] = {0};
      uint8_t copy_len = (len > WIFI_IP_ADDR_MAX_LEN) ? WIFI_IP_ADDR_MAX_LEN : len;
      memcpy(ip_addr, payload, copy_len);
      return (wifi_service_set_ap_ip(ip_addr) == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_PROMISC_START: {
      wifi_promiscuous_filter_t filter = {.filter_mask = WIFI_PROMIS_FILTER_MASK_ALL};
      wifi_service_promiscuous_start(promisc_noop_cb, &filter);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_PROMISC_STOP:
      wifi_service_promiscuous_stop();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_CH_HOP_START:
      wifi_service_start_channel_hopping();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_CH_HOP_STOP:
      wifi_service_stop_channel_hopping();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_APP_SCAN_AP:
      return start_ap_scan(false);

    case SPI_ID_WIFI_APP_SCAN_AP_DETAIL:
      return start_ap_scan(true);

    case SPI_ID_WIFI_APP_SCAN_CLIENT:
      return spi_bridge_async_scan_start(scan_fn_app_client) ? SPI_STATUS_OK : SPI_STATUS_BUSY;

    case SPI_ID_WIFI_APP_BEACON_SPAM: {
      bool ok;
      if (len == 0) {
        ok = beacon_spam_start_random();
      } else {
        char path[WIFI_PATH_MAX_LEN] = {0};
        size_t copy_len = len;
        if (copy_len >= sizeof(path))
          copy_len = sizeof(path) - 1;
        memcpy(path, payload, copy_len);
        ok = beacon_spam_start_custom(path);
      }
      if (!ok)
        return SPI_STATUS_ERROR;
      return open_session(SPI_ID_WIFI_APP_BEACON_SPAM,
                          killed_beacon_spam,
                          out_resp_payload,
                          out_resp_len,
                          beacon_spam_stop);
    }

    case SPI_ID_WIFI_APP_DEAUTHER: {
      if (len < WIFI_DEAUTHER_MIN_PAYLOAD)
        return SPI_STATUS_ERROR;
      wifi_ap_record_t target = {0};
      memcpy(target.bssid, payload, WIFI_MAC_LEN);
      if (len >= 14)
        target.primary = payload[13];
      uint8_t client[WIFI_MAC_LEN];
      memcpy(client, payload + WIFI_MAC_LEN, WIFI_MAC_LEN);
      wifi_deauther_frame_type_t type = (wifi_deauther_frame_type_t)payload[12];
      if (!wifi_deauther_start_targeted(&target, client, type))
        return SPI_STATUS_ERROR;
      return open_session(SPI_ID_WIFI_APP_DEAUTHER,
                          killed_deauther,
                          out_resp_payload,
                          out_resp_len,
                          wifi_deauther_stop);
    }

    case SPI_ID_WIFI_APP_FLOOD: {
      if (len < WIFI_FLOOD_MIN_PAYLOAD)
        return SPI_STATUS_ERROR;
      uint8_t type = payload[0];
      uint8_t bssid[WIFI_MAC_LEN];
      memcpy(bssid, payload + 1, WIFI_MAC_LEN);
      uint8_t channel = (len >= 8) ? payload[7] : 1;
      bool ok = false;
      if (type == WIFI_FLOOD_TYPE_AUTH)
        ok = wifi_flood_auth_start(bssid, channel);
      else if (type == WIFI_FLOOD_TYPE_ASSOC)
        ok = wifi_flood_assoc_start(bssid, channel);
      else if (type == WIFI_FLOOD_TYPE_PROBE)
        ok = wifi_flood_probe_start(bssid, channel);
      if (!ok)
        return SPI_STATUS_ERROR;
      return open_session(
          SPI_ID_WIFI_APP_FLOOD, killed_flood, out_resp_payload, out_resp_len, wifi_flood_stop);
    }

    case SPI_ID_WIFI_APP_SNIFFER: {
      // The companion app's live view wants raw frames across every channel. If
      // it omits the args, default to RAW + channel 0 (hopping) instead of
      // rejecting, so an empty START still streams something useful.
      // payload[0]: sniffer type, payload[1]: channel (0 = hop all).
      // payload[2] (optional): monitor_mode flag — counter/statistics only.
      // payload[3] (optional): band selector (dual/2.4/5 GHz).
      wifi_sniffer_type_t type =
          (len >= 1) ? (wifi_sniffer_type_t)payload[0] : WIFI_SNIFFER_TYPE_RAW;
      uint8_t channel = (len >= 2) ? payload[1] : 0;
      bool monitor_mode = (len >= 3) && (payload[2] != 0);
      uint8_t band = (len >= 4) ? payload[3] : SPI_WIFI_BAND_DUAL;
      bool preserve_channel = len == 5 && payload[4] == 1;
      if (len > 5 || (len == 5 && payload[4] > 1) || type >= WIFI_SNIFFER_TYPE_COUNT ||
          band > SPI_WIFI_BAND_5G ||
          (preserve_channel && (channel != 0 || band != SPI_WIFI_BAND_DUAL)))
        return SPI_STATUS_INVALID_ARG;
      if (wifi_service_is_busy() ||
          (!host_web_wifi_command_allowed(SPI_ID_WIFI_STOP) && !preserve_channel))
        return SPI_STATUS_BUSY;
      if (!preserve_channel && wifi_service_set_analysis_band(band) != ESP_OK)
        return SPI_STATUS_INVALID_ARG;
      wifi_sniffer_set_monitor_mode(monitor_mode);
      spi_bridge_stream_enable(SPI_ID_WIFI_APP_SNIFFER, true);
      if (!(preserve_channel ? wifi_sniffer_start_current_channel(type)
                             : wifi_sniffer_start(type, channel))) {
        spi_bridge_stream_enable(SPI_ID_WIFI_APP_SNIFFER, false);
        return SPI_STATUS_ERROR;
      }
      uint32_t sid = session_manager_start(SPI_ID_WIFI_APP_SNIFFER, wifi_sniffer_session_killed);
      if (sid == SPI_SESSION_INVALID_ID) {
        wifi_sniffer_stop();
        spi_bridge_stream_enable(SPI_ID_WIFI_APP_SNIFFER, false);
        return SPI_STATUS_ERROR;
      }
      wifi_sniffer_bind_session(sid);
      spi_session_resp_t resp = {.session_id = sid};
      memcpy(out_resp_payload, &resp, sizeof(resp));
      *out_resp_len = sizeof(resp);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_APP_EVIL_TWIN: {
      if (len == 0)
        return SPI_STATUS_INVALID_ARG;
      char ssid[WIFI_SSID_BUF_LEN] = {0};
      const uint8_t *bssid = NULL;
      uint8_t channel = 0;
      uint8_t ssid_len = len;
      if (len >= 2 && payload[0] == SPI_WIFI_EVIL_TWIN_PAYLOAD_VERSION &&
          payload[1] <= WIFI_SSID_MAX_LEN &&
          (len == (uint8_t)(2 + payload[1] + SPI_WIFI_EVIL_TWIN_BSSID_LEN) ||
           len == (uint8_t)(2 + payload[1] + SPI_WIFI_EVIL_TWIN_BSSID_LEN +
                            SPI_WIFI_EVIL_TWIN_CHANNEL_LEN))) {
        ssid_len = payload[1];
        memcpy(ssid, payload + 2, ssid_len);
        bssid = payload + 2 + ssid_len;
        if (len == (uint8_t)(2 + payload[1] + SPI_WIFI_EVIL_TWIN_BSSID_LEN +
                             SPI_WIFI_EVIL_TWIN_CHANNEL_LEN))
          channel = payload[2 + ssid_len + SPI_WIFI_EVIL_TWIN_BSSID_LEN];
      } else {
        uint8_t copy_len = (len > WIFI_SSID_MAX_LEN) ? WIFI_SSID_MAX_LEN : len;
        memcpy(ssid, payload, copy_len);
        ssid_len = copy_len;
      }
      if (ssid_len == 0)
        return SPI_STATUS_INVALID_ARG;
      // Async: the portal bring-up (~1.5 s) runs on a task so this returns the
      // session id immediately and the P4 can start heartbeating right away.
      if (evil_twin_start_attack_async_with_bssid_channel(ssid, NULL, bssid, channel) != ESP_OK)
        return SPI_STATUS_ERROR;
      return open_session(SPI_ID_WIFI_APP_EVIL_TWIN,
                          killed_evil_twin,
                          out_resp_payload,
                          out_resp_len,
                          evil_twin_stop_attack);
    }

    case SPI_ID_WIFI_APP_DEAUTH_DET:
      deauther_detector_start();
      return open_session(SPI_ID_WIFI_APP_DEAUTH_DET,
                          killed_deauth_det,
                          out_resp_payload,
                          out_resp_len,
                          deauther_detector_stop);

    case SPI_ID_WIFI_APP_PROBE_MON:
      if (!probe_monitor_start())
        return SPI_STATUS_BUSY;
      {
        uint16_t count;
        probe_monitor_record_t *results = probe_monitor_get_results(&count);
        spi_bridge_provide_results_dynamic(
            results, probe_monitor_get_count_ptr(), sizeof(probe_monitor_record_t));
      }
      return open_session(SPI_ID_WIFI_APP_PROBE_MON,
                          killed_probe_mon,
                          out_resp_payload,
                          out_resp_len,
                          probe_monitor_stop);

    case SPI_ID_WIFI_APP_SIGNAL_MON: {
      if (len < WIFI_SIGNAL_MON_MIN_LEN)
        return SPI_STATUS_ERROR;
      signal_monitor_start(payload, payload[6]);
      return open_session(SPI_ID_WIFI_APP_SIGNAL_MON,
                          killed_signal_mon,
                          out_resp_payload,
                          out_resp_len,
                          signal_monitor_stop);
    }

    case SPI_ID_WIFI_SNIFFER_SET_SNAPLEN: {
      if (len < 2)
        return SPI_STATUS_INVALID_ARG;
      uint16_t snaplen = 0;
      memcpy(&snaplen, payload, sizeof(uint16_t));
      wifi_sniffer_set_snaplen(snaplen);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_SNIFFER_SET_VERBOSE:
      if (len < 1)
        return SPI_STATUS_INVALID_ARG;
      wifi_sniffer_set_verbose(payload[0] != 0);
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_SNIFFER_SAVE_FLASH: {
      if (len < 1)
        return SPI_STATUS_INVALID_ARG;
      char filename[SPI_WIFI_SNIFFER_FILENAME_MAX] = {0};
      uint8_t copy_len =
          (len >= SPI_WIFI_SNIFFER_FILENAME_MAX) ? (SPI_WIFI_SNIFFER_FILENAME_MAX - 1) : len;
      memcpy(filename, payload, copy_len);
      return wifi_sniffer_save_to_internal_flash(filename) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SNIFFER_SAVE_SD: {
      if (len < 1)
        return SPI_STATUS_INVALID_ARG;
      char filename[SPI_WIFI_SNIFFER_FILENAME_MAX] = {0};
      uint8_t copy_len =
          (len >= SPI_WIFI_SNIFFER_FILENAME_MAX) ? (SPI_WIFI_SNIFFER_FILENAME_MAX - 1) : len;
      memcpy(filename, payload, copy_len);
      return wifi_sniffer_save_to_sd_card(filename) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SNIFFER_FREE_BUFFER:
      wifi_sniffer_free_buffer();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_SNIFFER_STREAM_SD: {
      if (len < WIFI_SNIFFER_STREAM_MIN)
        return SPI_STATUS_INVALID_ARG;
      wifi_sniffer_type_t type = (wifi_sniffer_type_t)payload[0];
      uint8_t channel = payload[1];
      char filename[SPI_WIFI_SNIFFER_FILENAME_MAX] = {0};
      uint8_t name_len = (uint8_t)(len - 2);
      uint8_t copy_len = (name_len >= SPI_WIFI_SNIFFER_FILENAME_MAX)
                             ? (SPI_WIFI_SNIFFER_FILENAME_MAX - 1)
                             : name_len;
      memcpy(filename, payload + 2, copy_len);
      return wifi_sniffer_start_stream_sd(type, channel, filename) ? SPI_STATUS_OK
                                                                   : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_SNIFFER_CLEAR_PMKID:
      wifi_sniffer_clear_pmkid();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_SNIFFER_GET_PMKID_BSSID:
      wifi_sniffer_get_pmkid_bssid(out_resp_payload);
      *out_resp_len = WIFI_MAC_LEN;
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_SNIFFER_CLEAR_HANDSHAKE:
      wifi_sniffer_clear_handshake();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_SNIFFER_GET_HANDSHAKE_BSSID:
      wifi_sniffer_get_handshake_bssid(out_resp_payload);
      *out_resp_len = WIFI_MAC_LEN;
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_DEAUTH_STATUS:
      out_resp_payload[0] = wifi_deauther_is_running() ? 1 : 0;
      *out_resp_len = 1;
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_DEAUTH_SEND_RAW:
      if (len == 0)
        return SPI_STATUS_INVALID_ARG;
      wifi_deauther_send_raw_frame(payload, len);
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_ASSOC_REQUEST: {
      if (len < WIFI_ASSOC_MIN_PAYLOAD)
        return SPI_STATUS_INVALID_ARG;
      uint8_t ssid_len = payload[7];
      if (ssid_len > WIFI_SSID_MAX_LEN)
        return SPI_STATUS_INVALID_ARG;
      if (len < (uint8_t)(WIFI_ASSOC_MIN_PAYLOAD + ssid_len))
        return SPI_STATUS_INVALID_ARG;

      wifi_ap_record_t ap = {0};
      memcpy(ap.bssid, payload, WIFI_MAC_LEN);
      ap.primary = payload[6];
      memcpy(ap.ssid, payload + WIFI_ASSOC_MIN_PAYLOAD, ssid_len);
      ap.ssid[ssid_len] = '\0';

      wifi_deauther_send_association_request(&ap);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_DEAUTH_SEND_FRAME: {
      if (len < WIFI_DEAUTH_FRAME_MIN)
        return SPI_STATUS_INVALID_ARG;
      wifi_ap_record_t ap = {0};
      memcpy(ap.bssid, payload, WIFI_MAC_LEN);
      ap.primary = payload[7];
      wifi_deauther_frame_type_t type = (wifi_deauther_frame_type_t)payload[6];
      wifi_deauther_send_deauth_frame(&ap, type);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_DEAUTH_SEND_BROADCAST: {
      if (len < WIFI_DEAUTH_FRAME_MIN)
        return SPI_STATUS_INVALID_ARG;
      wifi_ap_record_t ap = {0};
      memcpy(ap.bssid, payload, WIFI_MAC_LEN);
      ap.primary = payload[7];
      wifi_deauther_frame_type_t type = (wifi_deauther_frame_type_t)payload[6];
      wifi_deauther_send_broadcast_deauth(&ap, type);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_TARGET_SCAN_START: {
      if (len < WIFI_TARGET_MIN_PAYLOAD)
        return SPI_STATUS_INVALID_ARG;
      const uint8_t *bssid = payload;
      uint8_t channel = payload[6];
      if (target_scanner_start(bssid, channel)) {
        target_scanner_record_t *results = target_scanner_get_live_results(NULL, NULL);
        spi_bridge_provide_results_dynamic(
            results, target_scanner_get_count_ptr(), sizeof(target_scanner_record_t));
        return SPI_STATUS_OK;
      }
      return SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_TARGET_SCAN_STATUS: {
      uint16_t count = 0;
      (void)target_scanner_get_live_results(&count, NULL);
      out_resp_payload[0] = target_scanner_is_scanning() ? 1 : 0;
      memcpy(out_resp_payload + 1, &count, sizeof(uint16_t));
      *out_resp_len = 3;
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_TARGET_SAVE_FLASH:
      return target_scanner_save_results_to_internal_flash() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_TARGET_SAVE_SD:
      return target_scanner_save_results_to_sd_card() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_TARGET_FREE:
      target_scanner_free_results();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_PROBE_SAVE_FLASH:
      return probe_monitor_save_results_to_internal_flash() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_PROBE_SAVE_SD:
      return probe_monitor_save_results_to_sd_card() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_EVIL_TWIN_TEMPLATE: {
      if (len < WIFI_EVIL_TWIN_TMPL_MIN)
        return SPI_STATUS_INVALID_ARG;
      uint8_t ssid_len = payload[0];
      if (ssid_len > WIFI_SSID_MAX_LEN)
        return SPI_STATUS_INVALID_ARG;
      if (len < (uint8_t)(1 + ssid_len + 1))
        return SPI_STATUS_INVALID_ARG;
      uint8_t template_len = payload[1 + ssid_len];
      if (len < (uint8_t)(1 + ssid_len + 1 + template_len))
        return SPI_STATUS_INVALID_ARG;

      char ssid[WIFI_SSID_BUF_LEN] = {0};
      char template_path[WIFI_TEMPLATE_PATH_LEN] = {0};
      memcpy(ssid, payload + 1, ssid_len);
      if (template_len > 0) {
        uint8_t copy_len =
            (template_len >= sizeof(template_path)) ? (sizeof(template_path) - 1) : template_len;
        memcpy(template_path, payload + 1 + ssid_len + 1, copy_len);
      }
      evil_twin_start_attack_async(ssid, template_path);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT: {
      size_t count = evil_twin_get_submission_count();
      out_resp_payload[0] = (count > UINT8_MAX) ? UINT8_MAX : (uint8_t)count;
      *out_resp_len = 1;
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION: {
      if (len != 3)
        return SPI_STATUS_INVALID_ARG;
      size_t index = payload[0];
      size_t offset = (size_t)payload[1] | ((size_t)payload[2] << 8);
      uint8_t chunk[SPI_WIFI_EVIL_TWIN_SUBMISSION_CHUNK_MAX];
      size_t chunk_len = 0;
      size_t total_size = 0;
      esp_err_t err = evil_twin_get_submission_chunk(
          index, offset, chunk, sizeof(chunk), &chunk_len, &total_size);
      if (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_INVALID_ARG)
        return SPI_STATUS_INVALID_ARG;
      if (err != ESP_OK || total_size > UINT16_MAX || chunk_len > UINT8_MAX)
        return SPI_STATUS_ERROR;
      out_resp_payload[0] = (uint8_t)(total_size & 0xFFU);
      out_resp_payload[1] = (uint8_t)((total_size >> 8) & 0xFFU);
      out_resp_payload[2] = (uint8_t)chunk_len;
      memcpy(out_resp_payload + SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE, chunk, chunk_len);
      *out_resp_len = (uint8_t)(SPI_WIFI_EVIL_TWIN_SUBMISSION_META_SIZE + chunk_len);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS:
      evil_twin_reset_submissions();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN: {
      if (len != 2 && len != 3)
        return SPI_STATUS_INVALID_ARG;
      uint16_t total_size = (uint16_t)(payload[0] | (payload[1] << 8));
      uint8_t slot = (len == 3) ? payload[2] : SPI_WIFI_EVIL_TWIN_TMPL_INDEX;
      esp_err_t err = evil_twin_tmpl_begin_slot(total_size, slot);
      if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_INVALID_SIZE)
        return SPI_STATUS_INVALID_ARG;
      return (err == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK: {
      esp_err_t err = evil_twin_tmpl_chunk(payload, len);
      if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_INVALID_SIZE)
        return SPI_STATUS_INVALID_ARG;
      return (err == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR: {
      if (len > 1)
        return SPI_STATUS_INVALID_ARG;
      uint8_t slot = (len == 1) ? payload[0] : SPI_WIFI_EVIL_TWIN_TMPL_ALL;
      esp_err_t err = evil_twin_tmpl_clear(slot);
      return (err == ESP_ERR_INVALID_ARG) ? SPI_STATUS_INVALID_ARG
             : (err == ESP_OK)            ? SPI_STATUS_OK
                                          : SPI_STATUS_ERROR;
    }

    case SPI_ID_WIFI_CLIENT_SAVE_FLASH:
      return client_scanner_save_results_to_internal_flash() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_CLIENT_SAVE_SD:
      return client_scanner_save_results_to_sd_card() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_AP_SAVE_FLASH:
      return ap_scanner_save_results_to_internal_flash() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_AP_SAVE_SD:
      return ap_scanner_save_results_to_sd_card() ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_WIFI_HOST_PROBE_START: {
      if (len != sizeof(s_probe_ip) || memchr(payload, '\0', len) == NULL)
        return SPI_STATUS_INVALID_ARG;
      memcpy(s_probe_ip, payload, sizeof(s_probe_ip));
      wifi_host_probe_reset();
      portENTER_CRITICAL(&s_probe_lock);
      s_probe_status = (spi_wifi_host_probe_status_t){.is_running = 1};
      portEXIT_CRITICAL(&s_probe_lock);
      if (spi_bridge_async_scan_start(host_probe_worker))
        return SPI_STATUS_OK;
      portENTER_CRITICAL(&s_probe_lock);
      s_probe_status = (spi_wifi_host_probe_status_t){.error = ESP_ERR_INVALID_STATE};
      portEXIT_CRITICAL(&s_probe_lock);
      return SPI_STATUS_BUSY;
    }

    case SPI_ID_WIFI_HOST_PROBE_STATUS:
      portENTER_CRITICAL(&s_probe_lock);
      memcpy(out_resp_payload, &s_probe_status, sizeof(s_probe_status));
      portEXIT_CRITICAL(&s_probe_lock);
      *out_resp_len = sizeof(s_probe_status);
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_HOST_PROBE_BATCH_START: {
      if (len != sizeof(spi_wifi_host_probe_batch_req_t))
        return SPI_STATUS_INVALID_ARG;
      spi_wifi_host_probe_batch_req_t request;
      memcpy(&request, payload, sizeof(request));
      if (request.count == 0 || request.count > SPI_WIFI_HOST_PROBE_BATCH_MAX ||
          ntohl(request.first_ip) > UINT32_MAX - (request.count - 1U))
        return SPI_STATUS_INVALID_ARG;
      for (size_t i = 0; i < sizeof(request.reserved); ++i)
        if (request.reserved[i] != 0)
          return SPI_STATUS_INVALID_ARG;
      s_probe_batch_req = request;
      wifi_host_probe_reset();
      portENTER_CRITICAL(&s_probe_lock);
      s_probe_batch_status = (spi_wifi_host_probe_batch_status_t){
          .first_ip = request.first_ip, .count = request.count, .is_running = 1};
      portEXIT_CRITICAL(&s_probe_lock);
      if (spi_bridge_async_scan_start(host_probe_batch_worker))
        return SPI_STATUS_OK;
      portENTER_CRITICAL(&s_probe_lock);
      s_probe_batch_status.error = ESP_ERR_INVALID_STATE;
      s_probe_batch_status.is_running = 0;
      portEXIT_CRITICAL(&s_probe_lock);
      return SPI_STATUS_BUSY;
    }

    case SPI_ID_WIFI_HOST_PROBE_BATCH_STATUS:
      portENTER_CRITICAL(&s_probe_lock);
      memcpy(out_resp_payload, &s_probe_batch_status, sizeof(s_probe_batch_status));
      portEXIT_CRITICAL(&s_probe_lock);
      *out_resp_len = sizeof(s_probe_batch_status);
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_UDP_SCAN_START: {
      // Validate before touching storage retained by an active worker.
      const size_t list_offset = sizeof(s_port_scan_req.ip);
      const size_t header_bytes = list_offset + 2 * sizeof(uint16_t);
      if (len < header_bytes || memchr(payload, '\0', list_offset) == NULL)
        return SPI_STATUS_INVALID_ARG;
      uint16_t capacity, count;
      memcpy(&capacity, payload + list_offset, sizeof(capacity));
      memcpy(&count, payload + list_offset + sizeof(capacity), sizeof(count));
      struct in_addr address;
      if (count == 0 || count > WIFI_UDP_SCAN_MAX_PORTS || capacity < count ||
          capacity > PORT_SCAN_MAX_RESULTS || len != header_bytes + count * sizeof(uint16_t) ||
          inet_pton(AF_INET, (const char *)payload, &address) != 1)
        return SPI_STATUS_INVALID_ARG;
      for (uint16_t i = 0; i < count; ++i) {
        uint16_t port;
        memcpy(&port, payload + header_bytes + i * sizeof(port), sizeof(port));
        if (port == 0)
          return SPI_STATUS_INVALID_ARG;
      }
      memset(&s_port_scan_req, 0, sizeof(s_port_scan_req));
      memcpy(s_port_scan_req.ip, payload, list_offset);
      if (!parse_port_list(payload, len, list_offset))
        return SPI_STATUS_INVALID_ARG;
      wifi_udp_scan_reset();
      s_port_scan_count = 0;
      spi_bridge_provide_results_dynamic(
          s_port_scan_records, &s_port_scan_count, sizeof(spi_port_scan_result_t));
      portENTER_CRITICAL(&s_udp_lock);
      s_udp_status = (spi_wifi_udp_scan_status_t){.is_running = 1};
      portEXIT_CRITICAL(&s_udp_lock);
      if (spi_bridge_async_scan_start(udp_scan_worker))
        return SPI_STATUS_OK;
      portENTER_CRITICAL(&s_udp_lock);
      s_udp_status = (spi_wifi_udp_scan_status_t){.error = ESP_ERR_INVALID_STATE};
      portEXIT_CRITICAL(&s_udp_lock);
      return SPI_STATUS_BUSY;
    }

    case SPI_ID_WIFI_UDP_SCAN_STATUS:
      portENTER_CRITICAL(&s_udp_lock);
      memcpy(out_resp_payload, &s_udp_status, sizeof(s_udp_status));
      portEXIT_CRITICAL(&s_udp_lock);
      *out_resp_len = sizeof(s_udp_status);
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_PORT_SCAN_TARGET_RANGE: {
      if (len < sizeof(spi_port_scan_range_req_t))
        return SPI_STATUS_INVALID_ARG;
      const spi_port_scan_range_req_t *req = (const spi_port_scan_range_req_t *)payload;
      memset(&s_port_scan_req, 0, sizeof(s_port_scan_req));
      s_port_scan_req.kind = PORT_SCAN_KIND_TARGET_RANGE;
      memcpy(s_port_scan_req.ip, req->ip, sizeof(s_port_scan_req.ip));
      s_port_scan_req.ip[sizeof(s_port_scan_req.ip) - 1] = '\0';
      s_port_scan_req.start_port = req->start_port;
      s_port_scan_req.end_port = req->end_port;
      s_port_scan_req.max_results = clamp_max_results(req->max_results);
      return start_port_scan();
    }

    case SPI_ID_WIFI_PORT_SCAN_TARGET_LIST: {
      // Packed: ip[16][max_results u16][count u16][ports u16 * count].
      if (len < 16)
        return SPI_STATUS_INVALID_ARG;
      memset(&s_port_scan_req, 0, sizeof(s_port_scan_req));
      s_port_scan_req.kind = PORT_SCAN_KIND_TARGET_LIST;
      memcpy(s_port_scan_req.ip, payload, sizeof(s_port_scan_req.ip));
      s_port_scan_req.ip[sizeof(s_port_scan_req.ip) - 1] = '\0';
      if (!parse_port_list(payload, len, 16))
        return SPI_STATUS_INVALID_ARG;
      return start_port_scan();
    }

    case SPI_ID_WIFI_PORT_SCAN_NETWORK: {
      // Range and list share this id; a payload the exact size of the range
      // struct is the range variant, anything else is the packed list variant.
      memset(&s_port_scan_req, 0, sizeof(s_port_scan_req));
      if (len == sizeof(spi_port_scan_network_req_t)) {
        const spi_port_scan_network_req_t *req = (const spi_port_scan_network_req_t *)payload;
        s_port_scan_req.kind = PORT_SCAN_KIND_NET_RANGE;
        memcpy(s_port_scan_req.ip, req->start_ip, sizeof(s_port_scan_req.ip));
        s_port_scan_req.ip[sizeof(s_port_scan_req.ip) - 1] = '\0';
        memcpy(s_port_scan_req.end_ip, req->end_ip, sizeof(s_port_scan_req.end_ip));
        s_port_scan_req.end_ip[sizeof(s_port_scan_req.end_ip) - 1] = '\0';
        s_port_scan_req.start_port = req->start_port;
        s_port_scan_req.end_port = req->end_port;
        s_port_scan_req.max_results = clamp_max_results(req->max_results);
      } else {
        // Packed list: start_ip[16] end_ip[16] [max u16][count u16][ports...].
        if (len < 32)
          return SPI_STATUS_INVALID_ARG;
        s_port_scan_req.kind = PORT_SCAN_KIND_NET_LIST;
        memcpy(s_port_scan_req.ip, payload, sizeof(s_port_scan_req.ip));
        s_port_scan_req.ip[sizeof(s_port_scan_req.ip) - 1] = '\0';
        memcpy(s_port_scan_req.end_ip, payload + 16, sizeof(s_port_scan_req.end_ip));
        s_port_scan_req.end_ip[sizeof(s_port_scan_req.end_ip) - 1] = '\0';
        if (!parse_port_list(payload, len, 32))
          return SPI_STATUS_INVALID_ARG;
      }
      return start_port_scan();
    }

    case SPI_ID_WIFI_PORT_SCAN_CIDR: {
      // Range and list share this id; disambiguated by payload size as above.
      memset(&s_port_scan_req, 0, sizeof(s_port_scan_req));
      if (len == sizeof(spi_port_scan_cidr_req_t)) {
        const spi_port_scan_cidr_req_t *req = (const spi_port_scan_cidr_req_t *)payload;
        s_port_scan_req.kind = PORT_SCAN_KIND_CIDR_RANGE;
        memcpy(s_port_scan_req.ip, req->base_ip, sizeof(s_port_scan_req.ip));
        s_port_scan_req.ip[sizeof(s_port_scan_req.ip) - 1] = '\0';
        s_port_scan_req.cidr = req->cidr;
        s_port_scan_req.start_port = req->start_port;
        s_port_scan_req.end_port = req->end_port;
        s_port_scan_req.max_results = clamp_max_results(req->max_results);
      } else {
        // Packed list: base_ip[16][cidr u8][max u16][count u16][ports...].
        if (len < 17)
          return SPI_STATUS_INVALID_ARG;
        s_port_scan_req.kind = PORT_SCAN_KIND_CIDR_LIST;
        memcpy(s_port_scan_req.ip, payload, sizeof(s_port_scan_req.ip));
        s_port_scan_req.ip[sizeof(s_port_scan_req.ip) - 1] = '\0';
        s_port_scan_req.cidr = payload[16];
        if (!parse_port_list(payload, len, 17))
          return SPI_STATUS_INVALID_ARG;
      }
      return start_port_scan();
    }

    case SPI_ID_WIFI_PORT_SCAN_STOP:
      port_scan_request_abort();
      wifi_host_probe_cancel();
      wifi_udp_scan_cancel();
      return SPI_STATUS_OK;

    case SPI_ID_WIFI_AP_STATUS:
      if (len != 0)
        return SPI_STATUS_INVALID_ARG;
      return get_ap_status(out_resp_payload, out_resp_len);

    case SPI_ID_WIFI_REGION_GET:
    case SPI_ID_WIFI_REGION_SET:
    case SPI_ID_WIFI_REGION_LIST: {
      wifi_dispatcher_region_response_t response = {.payload = out_resp_payload};
      spi_status_t status = region_command(id, payload, len, &response);
      *out_resp_len = response.length;
      return status;
    }

    case SPI_ID_WIFI_GET_AP_CLIENT_COUNT: {
      if (len != 0)
        return SPI_STATUS_INVALID_ARG;
      wifi_sta_list_t stations = {0};
      if (esp_wifi_ap_get_sta_list(&stations) != ESP_OK)
        return SPI_STATUS_ERROR;
      out_resp_payload[0] = (stations.num > UINT8_MAX) ? UINT8_MAX : (uint8_t)stations.num;
      *out_resp_len = 1;
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_GET_AP_CLIENTS: {
      if (len != 0)
        return SPI_STATUS_INVALID_ARG;
      wifi_sta_list_t stations = {0};
      if (esp_wifi_ap_get_sta_list(&stations) != ESP_OK)
        return SPI_STATUS_ERROR;
      uint8_t count =
          stations.num > SPI_WIFI_AP_CLIENT_MAX ? SPI_WIFI_AP_CLIENT_MAX : (uint8_t)stations.num;
      out_resp_payload[0] = count;
      for (uint8_t index = 0; index < count; index++) {
        spi_wifi_ap_client_t client = {0};
        memcpy(client.mac, stations.sta[index].mac, sizeof(client.mac));
        client.rssi = stations.sta[index].rssi;
        memcpy(out_resp_payload + 1 + (index * sizeof(client)), &client, sizeof(client));
      }
      *out_resp_len = (uint8_t)(1U + count * sizeof(spi_wifi_ap_client_t));
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_GET_MAC: {
      uint8_t iface = (len >= 1) ? payload[0] : 0;
      wifi_interface_t wif = (iface == 1) ? WIFI_IF_AP : WIFI_IF_STA;
      uint8_t mac[WIFI_MAC_LEN] = {0};
      if (esp_wifi_get_mac(wif, mac) != ESP_OK)
        return SPI_STATUS_ERROR;
      memcpy(out_resp_payload, mac, sizeof(mac));
      *out_resp_len = sizeof(mac);
      return SPI_STATUS_OK;
    }

    case SPI_ID_WIFI_GET_IP_INFO: {
      uint8_t iface = (len >= 1) ? payload[0] : 0;
      const char *key = (iface == 1) ? "WIFI_AP_DEF" : "WIFI_STA_DEF";
      esp_netif_t *netif = esp_netif_get_handle_from_ifkey(key);
      if (netif == NULL)
        return SPI_STATUS_ERROR;
      esp_netif_ip_info_t ip = {0};
      esp_netif_get_ip_info(netif, &ip);
      spi_wifi_ip_info_t info = {0};
      info.interface = iface;
      esp_wifi_get_mac((iface == 1) ? WIFI_IF_AP : WIFI_IF_STA, info.mac);
      info.ip = ip.ip.addr;
      info.netmask = ip.netmask.addr;
      info.gw = ip.gw.addr;
      memcpy(out_resp_payload, &info, sizeof(info));
      *out_resp_len = sizeof(info);
      return SPI_STATUS_OK;
    }

    case SPI_ID_MESH_WIFI_INIT: {
      if (len < sizeof(spi_mesh_init_t)) {
        return SPI_STATUS_INVALID_ARG;
      }
      spi_mesh_init_t req;
      memcpy(&req, payload, sizeof(req));
      return (meshtastic_tcp_init(req.node_num) == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_MESH_WIFI_STOP:
      meshtastic_tcp_stop();
      return SPI_STATUS_OK;

    default:
      return SPI_STATUS_ERROR;
  }
}

// Static functions

static void promisc_noop_cb(void *buf, wifi_promiscuous_pkt_type_t type) {
  (void)buf;
  (void)type;
}
