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

#include "dns_server.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

static const char *TAG = "DNS_SERVER";

#define DNS_PORT                53
#define DNS_BUF_SIZE            512
#define DNS_TASK_STACK_SIZE     4096
#define DNS_TASK_PRIORITY       SYS_PRIO_SERVICE_HI
#define DNS_RECV_TIMEOUT_S      1
#define DNS_STOP_TIMEOUT_MS     3000
#define DNS_START_TIMEOUT_MS    3000
#define DNS_RESPONSE_TTL        60
#define DNS_FALLBACK_IP         "172.0.0.1"
#define DNS_MAX_DOMAIN_LEN      128
#define DNS_MAX_LABEL_DEPTH     20
#define DNS_FLAGS_AUTH_RESPONSE 0x8500
#define DNS_FLAGS_NXDOMAIN      0x8503
#define DNS_FLAG_QUERY_RESPONSE 0x8000
#define DNS_COMPRESSION_PTR     0xC00C
#define DNS_TYPE_A              1
#define DNS_TYPE_ANY            255
#define DNS_CLASS_IN            1
#define DNS_IPV4_LEN            4

typedef struct __attribute__((packed)) {
  uint16_t id;
  uint16_t flags;
  uint16_t qdcount;
  uint16_t ancount;
  uint16_t nscount;
  uint16_t arcount;
} dns_server_header_t;

typedef struct __attribute__((packed)) {
  uint16_t qtype;
  uint16_t qclass;
} dns_server_question_tail_t;

typedef struct __attribute__((packed)) {
  uint16_t name;
  uint16_t type;
  uint16_t class;
  uint32_t ttl;
  uint16_t data_len;
  uint32_t ip_addr;
} dns_server_answer_t;

static TaskHandle_t s_task_handle = NULL;
static atomic_bool s_is_running;
static StaticSemaphore_t s_exit_storage;
static SemaphoreHandle_t s_exit_sem;
static StaticSemaphore_t s_ready_storage;
static SemaphoreHandle_t s_ready_sem;
static atomic_int s_start_error;

static int parse_dns_name(uint8_t *buffer, int len, int offset, char *out_name, int out_len);
static void send_dns_response(int sock,
                              struct sockaddr_in *client_addr,
                              socklen_t addr_len,
                              uint8_t *request_buf,
                              int request_len);
static void dns_server_task(void *pvParameters);

// Android runs its HTTPS connectivity probe against www.google.com. If we hijack it
// to the AP, the phone's TLS connect to :443 gets an instant RST and One UI
// short-circuits to "connected, no internet" before it ever runs the HTTP probe
// that reveals the portal. Returning NXDOMAIN makes the HTTPS probe fail at DNS
// instead, so the HTTP probe still fires. Everything else is hijacked to the AP.
static bool dns_is_https_probe_host(const char *name) {
  char lower[DNS_MAX_DOMAIN_LEN];
  size_t i = 0;
  for (; name[i] != '\0' && i < sizeof(lower) - 1; i++) {
    lower[i] = (char)tolower((unsigned char)name[i]);
  }
  lower[i] = '\0';
  return strcmp(lower, "www.google.com") == 0 || strcmp(lower, "play.googleapis.com") == 0;
}

esp_err_t start_dns_server(void) {
  if (s_task_handle != NULL && !s_is_running)
    stop_dns_server();
  if (s_task_handle != NULL) {
    ESP_LOGW(TAG, "DNS server already running or stopping");
    return ESP_ERR_INVALID_STATE;
  }
  if (s_exit_sem == NULL)
    s_exit_sem = xSemaphoreCreateBinaryStatic(&s_exit_storage);
  if (s_ready_sem == NULL)
    s_ready_sem = xSemaphoreCreateBinaryStatic(&s_ready_storage);
  if (s_exit_sem == NULL || s_ready_sem == NULL) {
    ESP_LOGE(TAG, "DNS completion semaphore allocation failed");
    return ESP_ERR_NO_MEM;
  }
  xSemaphoreTake(s_exit_sem, 0);
  xSemaphoreTake(s_ready_sem, 0);
  s_start_error = ESP_ERR_TIMEOUT;
  s_is_running = true;
  if (xTaskCreatePinnedToCoreWithCaps(dns_server_task,
                                      "dns_server",
                                      DNS_TASK_STACK_SIZE,
                                      NULL,
                                      DNS_TASK_PRIORITY,
                                      &s_task_handle,
                                      SYS_CORE_MAIN,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    s_is_running = false;
    ESP_LOGE(TAG, "DNS task allocation failed");
    return ESP_ERR_NO_MEM;
  }

  if (xSemaphoreTake(s_ready_sem, pdMS_TO_TICKS(DNS_START_TIMEOUT_MS)) != pdTRUE) {
    ESP_LOGE(TAG, "DNS server startup timed out");
    stop_dns_server();
    return ESP_ERR_TIMEOUT;
  }
  esp_err_t err = s_start_error;
  if (err != ESP_OK)
    stop_dns_server();
  return err;
}

esp_err_t stop_dns_server(void) {
  s_is_running = false;
  if (s_task_handle == NULL)
    return ESP_OK;
  if (xSemaphoreTake(s_exit_sem, pdMS_TO_TICKS(DNS_STOP_TIMEOUT_MS)) != pdTRUE) {
    ESP_LOGE(TAG, "DNS server is still stopping");
    return ESP_ERR_TIMEOUT;
  }
  vTaskDeleteWithCaps(s_task_handle);
  s_task_handle = NULL;
  ESP_LOGI(TAG, "DNS server stopped");
  return ESP_OK;
}

static int parse_dns_name(uint8_t *buffer, int len, int offset, char *out_name, int out_len) {
  int ptr = offset;
  int out_ptr = 0;
  int count = 0;

  if (out_name != NULL) {
    out_name[0] = '\0';
  }

  while (ptr < len) {
    uint8_t c = buffer[ptr];

    if (c == 0) {
      ptr++;
      return ptr - offset;
    }

    // Compression pointer (0xC0)
    if ((c & 0xC0) == 0xC0) {
      if (ptr + 1 >= len) {
        return 0;
      }
      return 0;
    }

    int label_len = c;
    ptr++;

    if (ptr + label_len >= len) {
      return 0;
    }

    if (out_name != NULL && out_ptr < out_len - 1) {
      if (out_ptr > 0) {
        out_name[out_ptr++] = '.';
      }
      for (int i = 0; i < label_len; i++) {
        if (out_ptr < out_len - 1) {
          char ch = buffer[ptr + i];
          out_name[out_ptr++] = isprint(ch) ? ch : '?';
        }
      }
      out_name[out_ptr] = '\0';
    }
    ptr += label_len;
    count++;
    if (count > DNS_MAX_LABEL_DEPTH) {
      return 0;
    }
  }
  return 0;
}

static void send_dns_response(int sock,
                              struct sockaddr_in *client_addr,
                              socklen_t addr_len,
                              uint8_t *request_buf,
                              int request_len) {
  uint8_t response_buf[DNS_BUF_SIZE];
  if (request_len > (int)sizeof(response_buf)) {
    return;
  }

  memset(response_buf, 0, sizeof(response_buf));

  if (request_len < (int)sizeof(dns_server_header_t)) {
    return;
  }

  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  esp_netif_ip_info_t ip_info;
  uint32_t target_ip = inet_addr(DNS_FALLBACK_IP);

  if (netif != NULL) {
    esp_netif_get_ip_info(netif, &ip_info);
    target_ip = ip_info.ip.addr;
  } else {
    ESP_LOGW(TAG, "Could not get AP handle, using fallback IP");
  }

  char domain_name[DNS_MAX_DOMAIN_LEN] = {0};
  int qname_len = parse_dns_name(
      request_buf, request_len, sizeof(dns_server_header_t), domain_name, sizeof(domain_name));

  if (qname_len <= 0) {
    ESP_LOGE(TAG, "Malformed domain name");
    return;
  }

  if (sizeof(dns_server_header_t) + qname_len + sizeof(dns_server_question_tail_t) >
      (size_t)request_len) {
    ESP_LOGE(TAG, "Truncated question section");
    return;
  }

  // Hijack every name to the AP like a real captive portal (so even the OS's bogus
  // DNS-manipulation probes resolve), EXCEPT the HTTPS probe host: NXDOMAIN it so
  // the phone's HTTPS probe fails at DNS instead of RST-ing on :443, which lets the
  // HTTP probe fire and expose the portal.
  memcpy(response_buf, request_buf, sizeof(dns_server_header_t));
  dns_server_header_t *resp_hdr = (dns_server_header_t *)response_buf;
  resp_hdr->nscount = 0;
  resp_hdr->arcount = 0;

  int question_full_len = qname_len + sizeof(dns_server_question_tail_t);
  memcpy(response_buf + sizeof(dns_server_header_t),
         request_buf + sizeof(dns_server_header_t),
         question_full_len);

  dns_server_question_tail_t question_tail;
  memcpy(
      &question_tail, request_buf + sizeof(dns_server_header_t) + qname_len, sizeof(question_tail));
  uint16_t query_type = ntohs(question_tail.qtype);
  uint16_t query_class = ntohs(question_tail.qclass);

  if (dns_is_https_probe_host(domain_name)) {
    if (query_class != DNS_CLASS_IN || (query_type != DNS_TYPE_A && query_type != DNS_TYPE_ANY)) {
      ESP_LOGI(TAG, "DNS query: %s type=%u -> NODATA", domain_name, query_type);
      resp_hdr->flags = htons(DNS_FLAGS_AUTH_RESPONSE);
      resp_hdr->ancount = 0;
      int nodata_total_len = sizeof(dns_server_header_t) + question_full_len;
      sendto(sock, response_buf, nodata_total_len, 0, (struct sockaddr *)client_addr, addr_len);
      return;
    }
    ESP_LOGI(TAG, "DNS query: %s -> NXDOMAIN (https-probe)", domain_name);
    resp_hdr->flags = htons(DNS_FLAGS_NXDOMAIN);
    resp_hdr->ancount = 0;
    int nx_total_len = sizeof(dns_server_header_t) + question_full_len;
    sendto(sock, response_buf, nx_total_len, 0, (struct sockaddr *)client_addr, addr_len);
    return;
  }

  if (query_class != DNS_CLASS_IN || (query_type != DNS_TYPE_A && query_type != DNS_TYPE_ANY)) {
    ESP_LOGI(TAG, "DNS query: %s type=%u -> NODATA", domain_name, query_type);
    resp_hdr->flags = htons(DNS_FLAGS_AUTH_RESPONSE);
    resp_hdr->ancount = 0;
    int nodata_total_len = sizeof(dns_server_header_t) + question_full_len;
    sendto(sock, response_buf, nodata_total_len, 0, (struct sockaddr *)client_addr, addr_len);
    return;
  }

  ESP_LOGI(TAG, "DNS query: %s -> AP", domain_name);
  resp_hdr->flags = htons(DNS_FLAGS_AUTH_RESPONSE);
  resp_hdr->ancount = htons(1);

  dns_server_answer_t *answer =
      (dns_server_answer_t *)(response_buf + sizeof(dns_server_header_t) + question_full_len);
  answer->name = htons(DNS_COMPRESSION_PTR);
  answer->type = htons(DNS_TYPE_A);
  answer->class = htons(DNS_CLASS_IN);
  answer->ttl = htonl(DNS_RESPONSE_TTL);
  answer->data_len = htons(DNS_IPV4_LEN);
  answer->ip_addr = target_ip;

  int response_total_len =
      sizeof(dns_server_header_t) + question_full_len + sizeof(dns_server_answer_t);
  sendto(sock, response_buf, response_total_len, 0, (struct sockaddr *)client_addr, addr_len);
}

static void dns_server_task(void *pvParameters) {
  (void)pvParameters;
  uint8_t rx_buffer[DNS_BUF_SIZE];
  struct sockaddr_in server_addr;
  struct sockaddr_in client_addr;
  socklen_t addr_len = sizeof(client_addr);

  server_addr.sin_family = AF_INET;
  server_addr.sin_port = htons(DNS_PORT);
  server_addr.sin_addr.s_addr = htonl(INADDR_ANY);

  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
  if (sock < 0) {
    ESP_LOGE(TAG, "Failed to create socket: %d", errno);
    goto cleanup;
  }

  struct timeval tv = {
      .tv_sec = DNS_RECV_TIMEOUT_S,
      .tv_usec = 0,
  };
  if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0 ||
      setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) {
    ESP_LOGE(TAG, "Failed to set socket timeouts: %d", errno);
    goto cleanup;
  }

  if (bind(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
    ESP_LOGE(TAG, "Failed to bind socket: %d", errno);
    goto cleanup;
  }

  s_start_error = ESP_OK;
  xSemaphoreGive(s_ready_sem);
  ESP_LOGI(TAG, "DNS server started on port %d", DNS_PORT);

  while (s_is_running) {
    int len =
        recvfrom(sock, rx_buffer, sizeof(rx_buffer), 0, (struct sockaddr *)&client_addr, &addr_len);

    if (len > 0) {
      if (len < (int)sizeof(dns_server_header_t)) {
        ESP_LOGW(TAG, "Packet too small: %d bytes", len);
        continue;
      }

      dns_server_header_t *header = (dns_server_header_t *)rx_buffer;
      uint16_t qdcount = ntohs(header->qdcount);

      if ((ntohs(header->flags) & DNS_FLAG_QUERY_RESPONSE) || qdcount != 1U) {
        continue;
      }

      send_dns_response(sock, &client_addr, addr_len, rx_buffer, len);
    }
  }

cleanup:
  if (sock >= 0)
    close(sock);
  if (s_start_error != ESP_OK)
    xSemaphoreGive(s_ready_sem);
  s_is_running = false;
  xSemaphoreGive(s_exit_sem);
  vTaskSuspend(NULL);
}
