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

"""Host coverage for the captive portal service and DNS response policy."""

from pathlib import Path
import os
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
HOST_CC = os.environ.get("HIGHBOY_HOST_CC", "/usr/bin/cc")
CAPTIVE_PORTAL_SOURCE = (
    ROOT / "firmware_c5/components/Service/wifi/captive_portal/captive_portal_service.c"
)
CAPTIVE_PORTAL_INCLUDE = (
    ROOT / "firmware_c5/components/Service/wifi/captive_portal/include"
)
DNS_SOURCE = ROOT / "firmware_c5/components/Service/dns_server/dns_server.c"
DNS_INCLUDE = ROOT / "firmware_c5/components/Service/dns_server/include"


SERVICE_STUBS = {
    "esp_err.h": r'''
#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED 0x2001
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED 0x2002
static inline const char *esp_err_to_name(esp_err_t error) {
  (void)error;
  return "stub";
}
''',
    "esp_http_server.h": r'''
#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <sys/types.h>
typedef struct httpd_req httpd_req_t;
typedef int httpd_method_t;
typedef int httpd_err_code_t;
typedef esp_err_t (*httpd_handler_t)(httpd_req_t *request);
typedef esp_err_t (*httpd_err_handler_func_t)(httpd_req_t *request, httpd_err_code_t error);
typedef struct {
  const char *uri;
  httpd_method_t method;
  httpd_handler_t handler;
} httpd_uri_t;
#define HTTP_GET 1
#define HTTPD_RESP_USE_STRLEN (-1)
#define HTTP_STATUS_INTERNAL_ERROR_500 500
esp_err_t httpd_resp_set_status(httpd_req_t *request, const char *status);
esp_err_t httpd_resp_set_hdr(httpd_req_t *request, const char *field, const char *value);
esp_err_t httpd_resp_set_type(httpd_req_t *request, const char *type);
esp_err_t httpd_resp_send(httpd_req_t *request, const char *body, ssize_t length);
''',
    "esp_log.h": r'''
#pragma once
static inline void stub_log_sink(const char *tag, const char *format, ...) {
  (void)tag;
  (void)format;
}
#define ESP_LOGI(tag, format, ...) stub_log_sink(tag, format, ##__VA_ARGS__)
#define ESP_LOGW(tag, format, ...) stub_log_sink(tag, format, ##__VA_ARGS__)
#define ESP_LOGE(tag, format, ...) stub_log_sink(tag, format, ##__VA_ARGS__)
''',
    "esp_netif.h": r'''
#pragma once
#include "esp_err.h"
#include <stdint.h>
typedef struct esp_netif esp_netif_t;
typedef struct {
  uint32_t addr;
} esp_ip4_addr_t;
typedef struct {
  esp_ip4_addr_t ip;
  esp_ip4_addr_t gw;
  esp_ip4_addr_t netmask;
} esp_netif_ip_info_t;
#define ESP_NETIF_OP_SET 1
#define ESP_NETIF_CAPTIVEPORTAL_URI 114
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(ip) 172, 0, 0, 1
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key);
esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info);
esp_err_t esp_netif_str_to_ip4(const char *text, esp_ip4_addr_t *addr);
esp_err_t esp_netif_set_ip_info(esp_netif_t *netif, const esp_netif_ip_info_t *info);
esp_err_t esp_netif_dhcps_stop(esp_netif_t *netif);
esp_err_t esp_netif_dhcps_start(esp_netif_t *netif);
esp_err_t esp_netif_dhcps_option(esp_netif_t *netif,
                                 int operation,
                                 int option,
                                 void *value,
                                 uint32_t length);
''',
    "dns_server.h": r'''
#pragma once
#include "esp_err.h"
esp_err_t start_dns_server(void);
esp_err_t stop_dns_server(void);
''',
    "http_server_service.h": r'''
#pragma once
#include "esp_http_server.h"
#include "esp_err.h"
#include <stdbool.h>
typedef struct httpd_req {
  const char *uri;
} httpd_req_t;
typedef int http_status_t;
esp_err_t start_web_server(void);
esp_err_t stop_http_server(void);
esp_err_t http_service_register_uri(const httpd_uri_t *uri);
esp_err_t http_service_register_404_handler(httpd_err_handler_func_t handler);
esp_err_t http_service_send_error(httpd_req_t *request, http_status_t code, const char *message);
''',
}


SERVICE_HARNESS = r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "captive_portal_service.h"
#include "dns_server.h"
#include "esp_netif.h"
#include "http_server_service.h"

static struct esp_netif s_netif;
static httpd_uri_t s_routes[24];
static size_t s_route_count;
static httpd_err_handler_func_t s_error_handler;
static int s_dns_start_calls;
static int s_dns_stop_calls;
static int s_http_start_calls;
static int s_http_stop_calls;
static esp_err_t s_dns_start_result;
static esp_err_t s_http_start_result;
static esp_err_t s_dhcp_option_result;
static int s_dhcp_stop_calls;
static int s_dhcp_start_calls;
static int s_dhcp_option_calls;
static int s_set_ip_info_calls;
static int s_last_dhcp_option;
static char s_last_dhcp_value[64];
static char s_response_status[32];
static char s_response_location[32];
static char s_response_type[64];
static char s_response_body[256];
static int s_portal_calls;

struct esp_netif {
  int unused;
};

static void reset_http_state(void) {
  memset(s_routes, 0, sizeof(s_routes));
  s_route_count = 0;
  s_error_handler = NULL;
  s_response_status[0] = '\0';
  s_response_location[0] = '\0';
  s_response_type[0] = '\0';
  s_response_body[0] = '\0';
}

esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) {
  assert(strcmp(key, "WIFI_AP_DEF") == 0);
  return &s_netif;
}

esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info) {
  assert(netif == &s_netif);
  info->ip.addr = 1;
  info->gw.addr = 1;
  info->netmask.addr = 0xFFFFFF00U;
  return ESP_OK;
}

esp_err_t esp_netif_str_to_ip4(const char *text, esp_ip4_addr_t *addr) {
  assert(strcmp(text, "172.0.0.1") == 0 || strcmp(text, "255.255.255.0") == 0);
  addr->addr = strcmp(text, "172.0.0.1") == 0 ? 0x010000ACU : 0x00FFFFFFU;
  return ESP_OK;
}

esp_err_t esp_netif_set_ip_info(esp_netif_t *netif, const esp_netif_ip_info_t *info) {
  assert(netif == &s_netif);
  assert(info != NULL);
  s_set_ip_info_calls++;
  return ESP_OK;
}

esp_err_t esp_netif_dhcps_stop(esp_netif_t *netif) {
  assert(netif == &s_netif);
  s_dhcp_stop_calls++;
  return ESP_OK;
}

esp_err_t esp_netif_dhcps_start(esp_netif_t *netif) {
  assert(netif == &s_netif);
  s_dhcp_start_calls++;
  return ESP_OK;
}

esp_err_t esp_netif_dhcps_option(esp_netif_t *netif,
                                 int operation,
                                 int option,
                                 void *value,
                                 uint32_t length) {
  assert(netif == &s_netif);
  assert(operation == ESP_NETIF_OP_SET);
  assert(option == ESP_NETIF_CAPTIVEPORTAL_URI);
  assert(length < sizeof(s_last_dhcp_value));
  s_dhcp_option_calls++;
  s_last_dhcp_option = option;
  memcpy(s_last_dhcp_value, value, length);
  s_last_dhcp_value[length] = '\0';
  return s_dhcp_option_result;
}

esp_err_t start_dns_server(void) {
  s_dns_start_calls++;
  return s_dns_start_result;
}

esp_err_t stop_dns_server(void) {
  s_dns_stop_calls++;
  return ESP_OK;
}

esp_err_t start_web_server(void) {
  s_http_start_calls++;
  reset_http_state();
  return s_http_start_result;
}

esp_err_t stop_http_server(void) {
  s_http_stop_calls++;
  return ESP_OK;
}

esp_err_t http_service_register_uri(const httpd_uri_t *uri) {
  assert(s_route_count < sizeof(s_routes) / sizeof(s_routes[0]));
  s_routes[s_route_count++] = *uri;
  return ESP_OK;
}

esp_err_t http_service_register_404_handler(httpd_err_handler_func_t handler) {
  s_error_handler = handler;
  return ESP_OK;
}

esp_err_t http_service_send_error(httpd_req_t *request, http_status_t code, const char *message) {
  (void)request;
  (void)code;
  (void)message;
  return ESP_FAIL;
}

esp_err_t httpd_resp_set_status(httpd_req_t *request, const char *status) {
  (void)request;
  snprintf(s_response_status, sizeof(s_response_status), "%s", status);
  return ESP_OK;
}

esp_err_t httpd_resp_set_hdr(httpd_req_t *request, const char *field, const char *value) {
  (void)request;
  if (strcmp(field, "Location") == 0)
    snprintf(s_response_location, sizeof(s_response_location), "%s", value);
  return ESP_OK;
}

esp_err_t httpd_resp_set_type(httpd_req_t *request, const char *type) {
  (void)request;
  snprintf(s_response_type, sizeof(s_response_type), "%s", type);
  return ESP_OK;
}

esp_err_t httpd_resp_send(httpd_req_t *request, const char *body, ssize_t length) {
  (void)request;
  size_t body_length = length == HTTPD_RESP_USE_STRLEN ? strlen(body) : (size_t)length;
  assert(body_length < sizeof(s_response_body));
  memcpy(s_response_body, body, body_length);
  s_response_body[body_length] = '\0';
  return ESP_OK;
}

static esp_err_t portal_handler(httpd_req_t *request) {
  assert(request != NULL);
  s_portal_calls++;
  return ESP_OK;
}

static esp_err_t route_handler(httpd_req_t *request) {
  (void)request;
  return ESP_OK;
}

static httpd_handler_t find_route(const char *uri) {
  for (size_t index = 0; index < s_route_count; index++) {
    if (strcmp(s_routes[index].uri, uri) == 0)
      return s_routes[index].handler;
  }
  return NULL;
}

int main(void) {
  static const httpd_uri_t routes[] = {
      {.uri = "/submit", .method = HTTP_GET, .handler = route_handler},
  };
  captive_portal_service_config_t config = {
      .routes = routes,
      .route_count = sizeof(routes) / sizeof(routes[0]),
      .portal_handler = portal_handler,
      .portal_path = "/",
  };

  s_dns_start_result = ESP_OK;
  s_http_start_result = ESP_OK;
  s_dhcp_option_result = ESP_OK;
  assert(captive_portal_service_start(NULL) == ESP_ERR_INVALID_ARG);
  assert(captive_portal_service_start(&config) == ESP_OK);
  assert(captive_portal_service_is_running());
  assert(s_dhcp_option_calls == 1);
  assert(s_last_dhcp_option == ESP_NETIF_CAPTIVEPORTAL_URI);
  assert(strcmp(s_last_dhcp_value, "http://172.0.0.1/.well-known/captive-portal") == 0);
  assert(s_set_ip_info_calls == 1);
  assert(s_dhcp_stop_calls == 2 && s_dhcp_start_calls == 2);
  assert(s_dns_start_calls == 1 && s_http_start_calls == 1);
  assert(find_route("/submit") == route_handler);

  static const char *redirect_routes[] = {
      "/generate_204",
      "/gen_204",
      "/library/test/success.html",
      "/success.txt",
      "/ncsi.txt",
      "/connecttest.txt",
      "/redirect",
      "/canonical.html",
      "/fwlink",
      "/detectportal.firefox.com/success.txt",
      "/client.msftconnecttest.com/redirect",
  };
  for (size_t index = 0; index < sizeof(redirect_routes) / sizeof(redirect_routes[0]); index++) {
    assert(find_route(redirect_routes[index]) != NULL);
  }

  httpd_handler_t probe = find_route("/*");
  assert(probe != NULL);
  httpd_req_t probe_request = {.uri = "/unmatched"};
  assert(probe(&probe_request) == ESP_OK);
  assert(s_portal_calls == 0);
  assert(strcmp(s_response_type, "text/html; charset=utf-8") == 0);
  assert(strstr(s_response_body, "http://172.0.0.1/") != NULL);
  httpd_handler_t android_probe = find_route("/generate_204");
  assert(android_probe != NULL);
  assert(android_probe(&probe_request) == ESP_OK);
  assert(strcmp(s_response_status, "302 Found") == 0);
  assert(strcmp(s_response_location, "http://172.0.0.1/") == 0);
  probe_request.uri = "/clients3.google.com/generate_204";
  assert(probe(&probe_request) == ESP_OK);
  assert(strcmp(s_response_status, "302 Found") == 0);
  assert(strcmp(s_response_location, "http://172.0.0.1/") == 0);
  httpd_handler_t apple_probe = find_route("/hotspot-detect.html");
  assert(apple_probe != NULL);
  probe_request.uri = "/hotspot-detect.html";
  assert(apple_probe(&probe_request) == ESP_OK);
  assert(strstr(s_response_body, "http://172.0.0.1/") != NULL);
  httpd_handler_t api = find_route("/.well-known/captive-portal");
  assert(api != NULL);
  assert(api(&probe_request) == ESP_OK);
  assert(strcmp(s_response_type, "application/captive+json") == 0);
  assert(strstr(s_response_body, "\"captive\":true") != NULL);
  assert(s_error_handler != NULL);
  assert(s_error_handler(&probe_request, 404) == ESP_OK);
  assert(strcmp(s_response_status, "302 Found") == 0);
  assert(strcmp(s_response_location, "http://172.0.0.1/") == 0);
  assert(strcmp(s_response_body, "Captive portal redirect") == 0);

  assert(captive_portal_service_start(&config) == ESP_ERR_INVALID_STATE);
  assert(captive_portal_service_stop() == ESP_OK);
  assert(!captive_portal_service_is_running());
  assert(s_dns_stop_calls == 1 && s_http_stop_calls == 1);

  s_dns_start_result = ESP_FAIL;
  assert(captive_portal_service_start(&config) == ESP_FAIL);
  assert(!captive_portal_service_is_running());
  assert(s_http_start_calls == 1);
  return 0;
}
'''


DNS_STUBS = {
    "esp_err.h": SERVICE_STUBS["esp_err.h"],
    "esp_log.h": SERVICE_STUBS["esp_log.h"],
    "esp_heap_caps.h": r'''
#pragma once
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
''',
    "esp_netif.h": r'''
#pragma once
#include "esp_err.h"
#include <stdint.h>
typedef struct esp_netif esp_netif_t;
typedef struct {
  uint32_t addr;
} esp_ip4_addr_t;
typedef struct {
  esp_ip4_addr_t ip;
} esp_netif_ip_info_t;
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key);
esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info);
''',
    "freertos/FreeRTOS.h": r'''
#pragma once
#include <stdint.h>
typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef void *TaskHandle_t;
typedef struct {
  int unused;
} StaticSemaphore_t;
typedef void *SemaphoreHandle_t;
#define pdTRUE 1
#define pdPASS 1
#define pdMS_TO_TICKS(value) (value)
''',
    "freertos/semphr.h": r'''
#pragma once
#include "freertos/FreeRTOS.h"
static inline SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage) {
  return storage;
}
static inline BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t timeout) {
  (void)semaphore;
  (void)timeout;
  return pdTRUE;
}
static inline BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore) {
  (void)semaphore;
  return pdTRUE;
}
''',
    "freertos/task.h": r'''
#pragma once
#include "freertos/FreeRTOS.h"
static inline BaseType_t xTaskCreatePinnedToCoreWithCaps(void (*task)(void *),
                                                         const char *name,
                                                         uint32_t stack,
                                                         void *argument,
                                                         int priority,
                                                         TaskHandle_t *handle,
                                                         int core,
                                                         uint32_t caps) {
  (void)task;
  (void)name;
  (void)stack;
  (void)argument;
  (void)priority;
  (void)handle;
  (void)core;
  (void)caps;
  return pdPASS;
}
static inline void vTaskDeleteWithCaps(TaskHandle_t handle) { (void)handle; }
static inline void vTaskSuspend(TaskHandle_t handle) { (void)handle; }
''',
    "sys_prio.h": r'''
#pragma once
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_MAIN 0
''',
    "lwip/netdb.h": r'''
#pragma once
#include <netdb.h>
''',
    "lwip/sockets.h": r'''
#pragma once
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
''',
}


DNS_HARNESS = r'''
#include <arpa/inet.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>

#include "esp_netif.h"

static struct esp_netif s_netif;
static uint8_t s_response[512];
static size_t s_response_length;

struct esp_netif {
  int unused;
};

esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) {
  assert(strcmp(key, "WIFI_AP_DEF") == 0);
  return &s_netif;
}

esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info) {
  assert(netif == &s_netif);
  info->ip.addr = inet_addr("192.168.4.1");
  return ESP_OK;
}

ssize_t test_sendto(int socket,
                    const void *message,
                    size_t length,
                    int flags,
                    const struct sockaddr *address,
                    socklen_t address_length) {
  (void)socket;
  (void)flags;
  (void)address;
  (void)address_length;
  assert(length <= sizeof(s_response));
  memcpy(s_response, message, length);
  s_response_length = length;
  return (ssize_t)length;
}

#define sendto test_sendto
#include "dns_server.c"
#undef sendto

static size_t append_name(uint8_t *packet, size_t offset, const char *name) {
  const char *label = name;
  while (*label != '\0') {
    const char *end = strchr(label, '.');
    size_t length = end == NULL ? strlen(label) : (size_t)(end - label);
    assert(length <= 63U);
    packet[offset++] = (uint8_t)length;
    memcpy(packet + offset, label, length);
    offset += length;
    label = end == NULL ? label + length : end + 1;
  }
  packet[offset++] = 0;
  return offset;
}

static void query(const char *name, uint16_t type, uint16_t query_class) {
  uint8_t packet[512] = {0};
  uint16_t id = htons(0x1234);
  uint16_t qdcount = htons(1);
  memcpy(packet, &id, sizeof(id));
  memcpy(packet + 4, &qdcount, sizeof(qdcount));
  size_t offset = append_name(packet, 12, name);
  uint16_t network_type = htons(type);
  uint16_t network_class = htons(query_class);
  memcpy(packet + offset, &network_type, sizeof(network_type));
  memcpy(packet + offset + 2, &network_class, sizeof(network_class));
  offset += 4;
  struct sockaddr_in client = {0};
  send_dns_response(1, &client, sizeof(client), packet, (int)offset);
}

static uint16_t response_flags(void) {
  uint16_t flags;
  memcpy(&flags, s_response + 2, sizeof(flags));
  return ntohs(flags);
}

static uint16_t response_answer_count(void) {
  uint16_t count;
  memcpy(&count, s_response + 6, sizeof(count));
  return ntohs(count);
}

int main(void) {
  query("example.com", 1, 1);
  assert(response_flags() == 0x8500);
  assert(response_answer_count() == 1);
  assert(s_response_length > 16U);
  uint16_t answer_type;
  memcpy(&answer_type, s_response + s_response_length - 16U + 2U, sizeof(answer_type));
  assert(ntohs(answer_type) == 1);

  query("example.com", 255, 1);
  assert(response_answer_count() == 1);

  query("example.com", 28, 1);
  assert(response_flags() == 0x8500);
  assert(response_answer_count() == 0);

  query("example.com", 65, 1);
  assert(response_answer_count() == 0);

  query("example.com", 1, 3);
  assert(response_answer_count() == 0);

  query("www.google.com", 1, 1);
  assert(response_flags() == 0x8503);
  assert(response_answer_count() == 0);

  query("www.google.com", 28, 1);
  assert(response_flags() == 0x8500);
  assert(response_answer_count() == 0);

  query("play.googleapis.com", 1, 1);
  assert(response_flags() == 0x8503);
  assert(response_answer_count() == 0);
  return 0;
}
'''


def write_stubs(directory: Path, stubs: dict[str, str]) -> None:
  for name, contents in stubs.items():
    path = directory / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(contents, encoding="utf-8")


class CaptivePortalServiceTests(unittest.TestCase):
  def compile_and_run(
      self, source: Path | None, harness: str, stubs: dict[str, str], includes: list[Path]
  ) -> None:
    with tempfile.TemporaryDirectory() as tmp:
      tmp_path = Path(tmp)
      stub_dir = tmp_path / "stubs"
      write_stubs(stub_dir, stubs)
      harness_path = tmp_path / "harness.c"
      harness_path.write_text(harness, encoding="utf-8")
      binary = tmp_path / "test"
      command = [
          HOST_CC,
          "-std=c11",
          "-Wall",
          "-Wextra",
          "-Werror",
          "-fsanitize=address,undefined",
          "-I",
          str(stub_dir),
      ]
      for include in includes:
        command.extend(["-I", str(include)])
      if source is not None:
        command.append(str(source))
      command.extend([str(harness_path), "-o", str(binary)])
      subprocess.run(command, check=True)
      subprocess.run([str(binary)], check=True)

  def test_captive_portal_service_lifecycle_and_probe_routing(self):
    self.compile_and_run(
        CAPTIVE_PORTAL_SOURCE,
        SERVICE_HARNESS,
        SERVICE_STUBS,
        [CAPTIVE_PORTAL_INCLUDE],
    )

  def test_dns_record_type_policy(self):
    self.compile_and_run(None, DNS_HARNESS, DNS_STUBS, [DNS_INCLUDE, DNS_SOURCE.parent])


if __name__ == "__main__":
  unittest.main()
