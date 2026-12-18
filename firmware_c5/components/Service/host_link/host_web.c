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

#include "host_web.h"
#include "wifi_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "host_link_gatt.h"
#include "sys_prio.h"

static const char *TAG = "HOST_WEB";

#define WEB_QUEUE_DEPTH               8
#define WEB_RX_SIZE                   512
#define WEB_RX_CHUNK_MAX              (SPI_HOST_WEB_CHUNK_MAX - SPI_RESP_STATUS_SIZE)
#define WEB_TOKEN_SIZE                16
#define WEB_TOKEN_HEX_SIZE            (WEB_TOKEN_SIZE * 2 + 1)
#define WEB_AUTH_HEADER_SIZE          (WEB_TOKEN_HEX_SIZE + 7)
#define WEB_HTTP_STACK                6144
#define WEB_SOCKET_TIMEOUT_SEC        2
#define WEB_LOCK_TIMEOUT_MS           20
#define WEB_IDLE_US                   (10LL * 1000000)
#define WEB_PAIR_US                   (30LL * 1000000)
#define WEB_BRIDGE_US                 (5LL * 1000000)
#define WEB_ORIGIN_SIZE               64
#define WEB_OPEN_RESPONSE_SIZE        64
#define WEB_SLOW_SEND_US              250000LL
#define WEB_SLOW_SEND_LOG_INTERVAL_US 5000000LL

extern const uint8_t companion_html_start[] asm("_binary_companion_html_gz_start");
extern const uint8_t companion_html_end[] asm("_binary_companion_html_gz_end");
extern const uint8_t companion_js_start[] asm("_binary_companion_js_gz_start");
extern const uint8_t companion_js_end[] asm("_binary_companion_js_gz_end");
extern const uint8_t companion_css_start[] asm("_binary_companion_css_gz_start");
extern const uint8_t companion_css_end[] asm("_binary_companion_css_gz_end");

typedef struct {
  uint16_t length;
  uint8_t data[SPI_HOST_WEB_FRAME_MAX];
} host_web_frame_t;

typedef struct {
  uint16_t length;
  uint16_t offset;
  uint8_t data[WEB_RX_SIZE];
} host_web_input_t;

typedef struct {
  host_web_frame_t output[WEB_QUEUE_DEPTH];
  host_web_input_t input[WEB_QUEUE_DEPTH];
  host_web_frame_t assembling;
  uint16_t expected;
  uint8_t http_output[SPI_HOST_WEB_FRAME_MAX];
} host_web_buffers_t;

static SemaphoreHandle_t s_lock;
static httpd_handle_t s_server;
static host_web_buffers_t *s_buffers;
static bool s_is_running;
static bool s_is_connected;
static bool s_is_authenticated;
static uint32_t s_session;
static uint8_t s_output_head, s_output_count, s_input_head, s_input_count;
static char s_token[WEB_TOKEN_HEX_SIZE];
static char s_address[SPI_HOST_WEB_IP_LEN];
static int64_t s_opened_us, s_last_http_us, s_last_bridge_us;
static int64_t s_next_slow_send_log_us;
static uint32_t s_suppressed_slow_sends;

static bool take_lock(void);
static void disconnect_locked(void);
static void expire_locked(void);
static esp_err_t serve_asset(httpd_req_t *request);
static esp_err_t open_session(httpd_req_t *request);
static esp_err_t receive_frame(httpd_req_t *request);
static esp_err_t transmit_frame(httpd_req_t *request);
static esp_err_t close_session(httpd_req_t *request);
static bool trusted_origin(httpd_req_t *request);
static bool authorize_locked(httpd_req_t *request);
static esp_err_t reply(httpd_req_t *request, const char *status, const char *body);

esp_err_t host_web_start(void) {
  if (s_lock == NULL) {
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
      ESP_LOGE(TAG, "Cannot allocate WebUI mutex");
      return ESP_ERR_NO_MEM;
    }
  }
  if (!take_lock())
    return ESP_ERR_TIMEOUT;
  bool is_running = s_is_running;
  xSemaphoreGive(s_lock);
  if (is_running)
    return ESP_OK;
  if (host_link_gatt_is_running())
    return ESP_ERR_INVALID_STATE;

  esp_err_t error = host_web_stop();
  if (error != ESP_OK)
    return error;
  error = wifi_service_companion_ap_start();
  if (error != ESP_OK)
    goto cleanup;
  esp_netif_ip_info_t info = {0};
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (netif == NULL || esp_netif_get_ip_info(netif, &info) != ESP_OK || info.ip.addr == 0) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  snprintf(s_address, sizeof(s_address), IPSTR, IP2STR(&info.ip));
  s_buffers = heap_caps_calloc(1, sizeof(*s_buffers), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_buffers == NULL) {
    ESP_LOGE(TAG, "Cannot allocate WebUI queues in PSRAM");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = SPI_HOST_WEB_PORT;
  config.core_id = SYS_CORE_MAIN;
  config.task_priority = SYS_PRIO_SERVICE_LO;
  config.stack_size = WEB_HTTP_STACK;
  config.max_uri_handlers = 8;
  config.max_open_sockets = 3;
  config.recv_wait_timeout = WEB_SOCKET_TIMEOUT_SEC;
  config.send_wait_timeout = WEB_SOCKET_TIMEOUT_SEC;
  config.lru_purge_enable = true;
  error = httpd_start(&s_server, &config);
  if (error != ESP_OK)
    goto cleanup;
  const httpd_uri_t routes[] = {
      {.uri = "/", .method = HTTP_GET, .handler = serve_asset},
      {.uri = "/app.js", .method = HTTP_GET, .handler = serve_asset},
      {.uri = "/app.css", .method = HTTP_GET, .handler = serve_asset},
      {.uri = "/api/companion/open", .method = HTTP_POST, .handler = open_session},
      {.uri = "/api/companion/tx", .method = HTTP_POST, .handler = receive_frame},
      {.uri = "/api/companion/rx", .method = HTTP_GET, .handler = transmit_frame},
      {.uri = "/api/companion/close", .method = HTTP_POST, .handler = close_session},
  };
  for (size_t index = 0; index < sizeof(routes) / sizeof(routes[0]); index++) {
    error = httpd_register_uri_handler(s_server, &routes[index]);
    if (error != ESP_OK)
      goto cleanup;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  disconnect_locked();
  s_last_bridge_us = esp_timer_get_time();
  s_is_running = true;
  xSemaphoreGive(s_lock);
  ESP_LOGI(TAG, "Companion WebUI available at http://%s", s_address);
  return ESP_OK;
cleanup:
  if (s_server != NULL) {
    esp_err_t stop_error = httpd_stop(s_server);
    if (stop_error != ESP_OK) {
      ESP_LOGE(TAG, "HTTP cleanup pending: %s", esp_err_to_name(stop_error));
      return stop_error;
    }
    s_server = NULL;
  }
  free(s_buffers);
  s_buffers = NULL;
  esp_err_t ap_error = wifi_service_companion_ap_stop();
  if (ap_error != ESP_OK)
    ESP_LOGW(TAG, "Companion AP cleanup pending: %s", esp_err_to_name(ap_error));
  ESP_LOGE(TAG, "Cannot start WebUI: %s", esp_err_to_name(error));
  return error;
}

esp_err_t host_web_stop(void) {
  if (s_lock == NULL)
    return ESP_OK;
  if (!take_lock())
    return ESP_ERR_TIMEOUT;
  s_is_running = false;
  disconnect_locked();
  xSemaphoreGive(s_lock);
  if (s_server != NULL) {
    esp_err_t error = httpd_stop(s_server);
    if (error != ESP_OK)
      return error;
    s_server = NULL;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  free(s_buffers);
  s_buffers = NULL;
  xSemaphoreGive(s_lock);
  esp_err_t error = wifi_service_companion_ap_stop();
  if (error != ESP_OK)
    return error;
  ESP_LOGI(TAG, "Companion WebUI stopped");
  return ESP_OK;
}

bool host_web_is_running(void) {
  if (!take_lock())
    return false;
  bool is_running = s_is_running;
  xSemaphoreGive(s_lock);
  return is_running;
}

bool host_web_wifi_command_allowed(spi_id_t command) {
  bool needs_ap_change = false;
  switch (command) {
    case SPI_ID_WIFI_STOP:
    case SPI_ID_WIFI_SET_AP:
    case SPI_ID_WIFI_SAVE_AP_CONFIG:
    case SPI_ID_WIFI_SET_AP_PASSWORD:
    case SPI_ID_WIFI_SET_AP_MAX_CONN:
    case SPI_ID_WIFI_SET_AP_IP:
    case SPI_ID_WIFI_SET_ENABLED:
    case SPI_ID_WIFI_APP_EVIL_TWIN:
    case SPI_ID_WIFI_EVIL_TWIN_TEMPLATE:
    case SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN:
    case SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK:
    case SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR:
      needs_ap_change = true;
      break;
    default:
      return true;
  }
  if (!needs_ap_change || s_lock == NULL)
    return true;
  if (!take_lock())
    return false;
  bool is_reserved = s_server != NULL || s_buffers != NULL || s_is_running;
  xSemaphoreGive(s_lock);
  return !is_reserved;
}

esp_err_t host_web_status(const spi_host_web_poll_t *poll, spi_host_web_status_t *out_status) {
  if (out_status == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!take_lock())
    return ESP_ERR_TIMEOUT;
  expire_locked();
  s_last_bridge_us = esp_timer_get_time();
  if (poll != NULL && s_is_connected && poll->session == s_session)
    s_is_authenticated = poll->authenticated != 0;
  *out_status = (spi_host_web_status_t){.session = s_session,
                                        .running = s_is_running,
                                        .connected = s_is_connected,
                                        .authenticated = s_is_authenticated,
                                        .tx_credits = WEB_QUEUE_DEPTH - s_output_count};
  memcpy(out_status->address, s_address, sizeof(out_status->address));
  xSemaphoreGive(s_lock);
  return ESP_OK;
}

esp_err_t host_web_push(const uint8_t *data, uint8_t length) {
  if (data == NULL || length <= sizeof(spi_host_web_chunk_t))
    return ESP_ERR_INVALID_ARG;
  spi_host_web_chunk_t header;
  memcpy(&header, data, sizeof(header));
  size_t payload_length = length - sizeof(header);
  if (header.total == 0 || header.total > SPI_HOST_WEB_FRAME_MAX || header.offset > header.total ||
      payload_length > header.total - header.offset)
    return ESP_ERR_INVALID_SIZE;
  if (!take_lock())
    return ESP_ERR_TIMEOUT;
  expire_locked();
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (!s_is_running || !s_is_connected || header.session != s_session)
    goto cleanup;
  host_web_frame_t *frame = &s_buffers->assembling;
  if (header.offset == 0) {
    frame->length = 0;
    s_buffers->expected = header.total;
  }
  if (header.offset != frame->length || s_buffers->expected != header.total)
    goto fail;
  memcpy(frame->data + frame->length, data + sizeof(header), payload_length);
  frame->length += payload_length;
  if (frame->length == header.total) {
    if (s_output_count == WEB_QUEUE_DEPTH)
      goto fail;
    uint8_t slot = (s_output_head + s_output_count) % WEB_QUEUE_DEPTH;
    s_buffers->output[slot] = *frame;
    s_output_count++;
    frame->length = 0;
  }
  error = ESP_OK;
  goto cleanup;
fail:
  disconnect_locked();
cleanup:
  xSemaphoreGive(s_lock);
  return error;
}

esp_err_t host_web_pull(uint32_t session, uint8_t *out_data, uint8_t *out_length) {
  if (out_data == NULL || out_length == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_length = 0;
  if (!take_lock())
    return ESP_ERR_TIMEOUT;
  expire_locked();
  if (!s_is_running || !s_is_connected || session != s_session) {
    xSemaphoreGive(s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  if (s_input_count != 0) {
    host_web_input_t *input = &s_buffers->input[s_input_head];
    size_t length = input->length - input->offset;
    if (length > WEB_RX_CHUNK_MAX)
      length = WEB_RX_CHUNK_MAX;
    spi_host_web_chunk_t header = {
        .session = s_session, .offset = input->offset, .total = input->length};
    memcpy(out_data, &header, sizeof(header));
    memcpy(out_data + sizeof(header), input->data + input->offset, length);
    *out_length = sizeof(header) + length;
    input->offset += length;
    if (input->offset == input->length) {
      s_input_head = (s_input_head + 1) % WEB_QUEUE_DEPTH;
      s_input_count--;
    }
  }
  xSemaphoreGive(s_lock);
  return ESP_OK;
}

static bool take_lock(void) {
  return s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(WEB_LOCK_TIMEOUT_MS)) == pdTRUE;
}

static void disconnect_locked(void) {
  s_is_connected = false;
  s_is_authenticated = false;
  memset(s_token, 0, sizeof(s_token));
  s_input_count = s_output_count = s_input_head = s_output_head = 0;
  if (s_buffers != NULL) {
    s_buffers->assembling.length = 0;
    s_buffers->expected = 0;
  }
}

static void expire_locked(void) {
  int64_t now = esp_timer_get_time();
  if (s_is_connected &&
      (now - s_last_http_us > WEB_IDLE_US || now - s_last_bridge_us > WEB_BRIDGE_US ||
       (!s_is_authenticated && now - s_opened_us > WEB_PAIR_US)))
    disconnect_locked();
}

static bool trusted_origin(httpd_req_t *request) {
  char host[WEB_ORIGIN_SIZE], origin[WEB_ORIGIN_SIZE], expected[WEB_ORIGIN_SIZE];
  if (httpd_req_get_hdr_value_str(request, "Host", host, sizeof(host)) != ESP_OK)
    return false;
  snprintf(expected, sizeof(expected), "%s:%u", s_address, SPI_HOST_WEB_PORT);
  if (strcmp(host, s_address) != 0 && strcmp(host, expected) != 0)
    return false;
  if (httpd_req_get_hdr_value_len(request, "Origin") != 0) {
    if (httpd_req_get_hdr_value_str(request, "Origin", origin, sizeof(origin)) != ESP_OK)
      return false;
    if (strncmp(origin, "http://", 7) != 0 || strcmp(origin + 7, host) != 0)
      return false;
  }
  return true;
}

static bool authorize_locked(httpd_req_t *request) {
  expire_locked();
  if (!s_is_running || !s_is_connected)
    return false;
  char auth[WEB_AUTH_HEADER_SIZE];
  if (httpd_req_get_hdr_value_str(request, "Authorization", auth, sizeof(auth)) != ESP_OK ||
      strlen(auth) != sizeof(auth) - 1 || memcmp(auth, "Bearer ", 7) != 0)
    return false;
  uint8_t difference = 0;
  for (size_t index = 0; index < WEB_TOKEN_HEX_SIZE - 1; index++)
    difference |= auth[index + 7] ^ s_token[index];
  if (difference != 0)
    return false;
  s_last_http_us = esp_timer_get_time();
  return true;
}

static esp_err_t send_response(httpd_req_t *request, const char *data, size_t length) {
  const int64_t started_us = esp_timer_get_time();
  esp_err_t error = httpd_resp_send(request, data, length);
  const int64_t finished_us = esp_timer_get_time();
  const int64_t elapsed_us = finished_us - started_us;
  if (elapsed_us >= WEB_SLOW_SEND_US) {
    if (finished_us >= s_next_slow_send_log_us) {
      const char *route = "control";
      if (strcmp(request->uri, "/api/companion/rx") == 0)
        route = "rx";
      else if (strcmp(request->uri, "/api/companion/tx") == 0)
        route = "tx";
      ESP_LOGW(TAG,
               "HTTP send slow: route=%s duration_us=%lld bytes=%u result=0x%x suppressed=%lu",
               route,
               (long long)elapsed_us,
               (unsigned)length,
               (unsigned)error,
               (unsigned long)s_suppressed_slow_sends);
      s_suppressed_slow_sends = 0;
      s_next_slow_send_log_us = finished_us + WEB_SLOW_SEND_LOG_INTERVAL_US;
    } else if (s_suppressed_slow_sends < UINT32_MAX) {
      ++s_suppressed_slow_sends;
    }
  }
  return error;
}

static esp_err_t reply(httpd_req_t *request, const char *status, const char *body) {
  httpd_resp_set_status(request, status);
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
  return send_response(request, body, body == NULL ? 0 : strlen(body));
}

static esp_err_t serve_asset(httpd_req_t *request) {
  if (!trusted_origin(request))
    return reply(request, "403 Forbidden", "Invalid origin");
  const uint8_t *start = companion_html_start, *end = companion_html_end;
  const char *type = "text/html; charset=utf-8";
  if (strcmp(request->uri, "/app.js") == 0) {
    start = companion_js_start;
    end = companion_js_end;
    type = "text/javascript; charset=utf-8";
  } else if (strcmp(request->uri, "/app.css") == 0) {
    start = companion_css_start;
    end = companion_css_end;
    type = "text/css; charset=utf-8";
  }
  httpd_resp_set_type(request, type);
  httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(request,
                     "Content-Security-Policy",
                     "default-src 'self'; script-src 'self'; style-src 'self'; "
                     "img-src 'self' data: blob:; connect-src 'self' http://127.0.0.1:*; "
                     "frame-ancestors 'none'; object-src 'none'; base-uri 'none'");
  return httpd_resp_send(request, (const char *)start, end - start);
}

static esp_err_t open_session(httpd_req_t *request) {
  if (!trusted_origin(request) || request->content_len != 0)
    return reply(request, "403 Forbidden", "Invalid request");
  if (!take_lock())
    return reply(request, "503 Service Unavailable", "Busy");
  expire_locked();
  if (!s_is_running || esp_timer_get_time() - s_last_bridge_us > WEB_BRIDGE_US) {
    xSemaphoreGive(s_lock);
    return reply(request, "503 Service Unavailable", "P4 unavailable");
  }
  if (s_is_connected) {
    xSemaphoreGive(s_lock);
    return reply(request, "409 Conflict", "Companion already connected");
  }
  uint8_t random[WEB_TOKEN_SIZE];
  esp_fill_random(random, sizeof(random));
  for (size_t index = 0; index < sizeof(random); index++)
    snprintf(s_token + index * 2, 3, "%02x", random[index]);
  if (++s_session == 0)
    ++s_session;
  s_is_connected = true;
  s_is_authenticated = false;
  s_opened_us = s_last_http_us = esp_timer_get_time();
  char response[WEB_OPEN_RESPONSE_SIZE];
  snprintf(response, sizeof(response), "{\"session\":\"%s\"}", s_token);
  xSemaphoreGive(s_lock);
  httpd_resp_set_type(request, "application/json");
  return reply(request, "200 OK", response);
}

static esp_err_t receive_frame(httpd_req_t *request) {
  if (!trusted_origin(request) || request->content_len == 0 || request->content_len > WEB_RX_SIZE)
    return reply(request, "400 Bad Request", "Invalid frame size");
  if (!take_lock())
    return reply(request, "503 Service Unavailable", "Busy");
  bool is_authorized = authorize_locked(request);
  uint32_t session = s_session;
  xSemaphoreGive(s_lock);
  if (!is_authorized)
    return reply(request, "401 Unauthorized", "Session expired");
  uint8_t frame[WEB_RX_SIZE];
  size_t used = 0;
  while (used < request->content_len) {
    int received = httpd_req_recv(request, (char *)frame + used, request->content_len - used);
    if (received <= 0)
      return ESP_FAIL;
    used += received;
  }
  if (!take_lock())
    return reply(request, "503 Service Unavailable", "Busy");
  if (!s_is_connected || session != s_session || s_input_count == WEB_QUEUE_DEPTH) {
    if (session == s_session)
      disconnect_locked();
    xSemaphoreGive(s_lock);
    return reply(request, "503 Service Unavailable", "Session closed");
  }
  uint8_t slot = (s_input_head + s_input_count) % WEB_QUEUE_DEPTH;
  s_buffers->input[slot].length = used;
  s_buffers->input[slot].offset = 0;
  memcpy(s_buffers->input[slot].data, frame, used);
  s_input_count++;
  xSemaphoreGive(s_lock);
  return reply(request, "204 No Content", NULL);
}

static esp_err_t transmit_frame(httpd_req_t *request) {
  if (!trusted_origin(request))
    return reply(request, "403 Forbidden", "Invalid origin");
  if (!take_lock())
    return reply(request, "503 Service Unavailable", "Busy");
  if (!authorize_locked(request)) {
    xSemaphoreGive(s_lock);
    return reply(request, "401 Unauthorized", "Session expired");
  }
  size_t length = 0;
  if (s_output_count != 0) {
    length = s_buffers->output[s_output_head].length;
    memcpy(s_buffers->http_output, s_buffers->output[s_output_head].data, length);
    s_output_head = (s_output_head + 1) % WEB_QUEUE_DEPTH;
    s_output_count--;
  }
  xSemaphoreGive(s_lock);
  if (length == 0)
    return reply(request, "204 No Content", NULL);
  httpd_resp_set_type(request, "application/octet-stream");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return send_response(request, (const char *)s_buffers->http_output, length);
}

static esp_err_t close_session(httpd_req_t *request) {
  if (!trusted_origin(request))
    return reply(request, "403 Forbidden", "Invalid origin");
  if (!take_lock())
    return reply(request, "503 Service Unavailable", "Busy");
  bool is_authorized = authorize_locked(request);
  if (is_authorized)
    disconnect_locked();
  xSemaphoreGive(s_lock);
  return reply(request, is_authorized ? "204 No Content" : "401 Unauthorized", NULL);
}
