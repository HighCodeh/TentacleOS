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

#include "captive_portal_service.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"

#include "dns_server.h"
#include "http_server_service.h"

static const char *TAG = "CAPTIVE_PORTAL";

#define CAPTIVE_PORTAL_URI_MAX_LEN          64U
#define CAPTIVE_PORTAL_API_PATH             "/.well-known/captive-portal"
#define CAPTIVE_PORTAL_API_CONTENT_TYPE     "application/captive+json"
#define CAPTIVE_PORTAL_PROBE_CONTENT_TYPE   "text/html; charset=utf-8"
#define CAPTIVE_PORTAL_PROBE_BODY_MAX       256U
#define CAPTIVE_PORTAL_HTTP_STATUS_REDIRECT "302 Found"
#define CAPTIVE_PORTAL_REDIRECT_BODY        "Captive portal redirect"
#define CAPTIVE_PORTAL_GATEWAY_IP           "172.0.0.1"
#define CAPTIVE_PORTAL_GATEWAY_NETMASK      "255.255.255.0"

static const char *CAPTIVE_PORTAL_REDIRECT_PATHS[] = {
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
#define CAPTIVE_PORTAL_REDIRECT_PATH_COUNT \
  (sizeof(CAPTIVE_PORTAL_REDIRECT_PATHS) / sizeof(CAPTIVE_PORTAL_REDIRECT_PATHS[0]))

static const char *CAPTIVE_PORTAL_REDIRECT_TOKENS[] = {
    "detectportal",
    "connecttest",
    "success",
    "generate",
    "msftconnecttest",
    "clients3.google.com",
    "ncsi",
    "nmcheck",
    "gnome",
    "ubuntu",
    "canonical",
    "networkcheck",
    "hotspot",
};
#define CAPTIVE_PORTAL_REDIRECT_TOKEN_COUNT \
  (sizeof(CAPTIVE_PORTAL_REDIRECT_TOKENS) / sizeof(CAPTIVE_PORTAL_REDIRECT_TOKENS[0]))

static bool s_is_running = false;
static esp_err_t (*s_portal_handler)(httpd_req_t *req) = NULL;
static char s_portal_path[CAPTIVE_PORTAL_URI_MAX_LEN];
static char s_portal_url[CAPTIVE_PORTAL_URI_MAX_LEN];
static char s_captive_portal_uri[CAPTIVE_PORTAL_URI_MAX_LEN];
static esp_netif_t *s_ap_netif = NULL;
static esp_netif_ip_info_t s_previous_ip_info;
static bool s_has_previous_ip_info = false;

static size_t bounded_string_length(const char *value, size_t max_length);
static bool captive_portal_uri_requires_redirect(const char *uri);
static esp_err_t captive_portal_probe_handler(httpd_req_t *req);
static esp_err_t captive_portal_redirect_probe_handler(httpd_req_t *req);
static esp_err_t captive_portal_api_handler(httpd_req_t *req);
static esp_err_t captive_portal_error_handler(httpd_req_t *req, httpd_err_code_t err);
static esp_err_t configure_captive_portal_ap_ip(void);
static esp_err_t restore_captive_portal_ap_ip(void);
static esp_err_t set_captive_portal_dhcp_option(void);

esp_err_t captive_portal_service_start(const captive_portal_service_config_t *config) {
  if (config == NULL || config->portal_handler == NULL || config->portal_path == NULL ||
      config->portal_path[0] != '/' ||
      bounded_string_length(config->portal_path, sizeof(s_portal_path)) >= sizeof(s_portal_path) ||
      (config->route_count > 0U && config->routes == NULL)) {
    return ESP_ERR_INVALID_ARG;
  }
  if (s_is_running) {
    return ESP_ERR_INVALID_STATE;
  }

  memcpy(s_portal_path, config->portal_path, strlen(config->portal_path) + 1U);
  s_portal_handler = config->portal_handler;

  esp_err_t err = configure_captive_portal_ap_ip();
  if (err != ESP_OK) {
    goto cleanup;
  }

  err = set_captive_portal_dhcp_option();
  if (err != ESP_OK) {
    goto cleanup;
  }

  err = start_dns_server();
  if (err != ESP_OK) {
    goto cleanup;
  }

  err = start_web_server();
  if (err != ESP_OK) {
    goto cleanup_dns;
  }

  for (size_t index = 0; index < config->route_count; index++) {
    err = http_service_register_uri(&config->routes[index]);
    if (err != ESP_OK) {
      goto cleanup_http;
    }
  }

  const httpd_uri_t api_uri = {
      .uri = CAPTIVE_PORTAL_API_PATH,
      .method = HTTP_GET,
      .handler = captive_portal_api_handler,
  };
  err = http_service_register_uri(&api_uri);
  if (err != ESP_OK) {
    goto cleanup_http;
  }

  const httpd_uri_t redirect_probe_uri = {
      .uri = NULL,
      .method = HTTP_GET,
      .handler = captive_portal_redirect_probe_handler,
  };
  for (size_t index = 0; index < CAPTIVE_PORTAL_REDIRECT_PATH_COUNT; index++) {
    httpd_uri_t route = redirect_probe_uri;
    route.uri = CAPTIVE_PORTAL_REDIRECT_PATHS[index];
    err = http_service_register_uri(&route);
    if (err != ESP_OK) {
      goto cleanup_http;
    }
  }

  const httpd_uri_t hotspot_detect_uri = {
      .uri = "/hotspot-detect.html",
      .method = HTTP_GET,
      .handler = captive_portal_probe_handler,
  };
  err = http_service_register_uri(&hotspot_detect_uri);
  if (err != ESP_OK) {
    goto cleanup_http;
  }

  httpd_uri_t probe_uri = {
      .uri = "/*",
      .method = HTTP_GET,
      .handler = captive_portal_probe_handler,
  };
  err = http_service_register_uri(&probe_uri);
  if (err != ESP_OK) {
    goto cleanup_http;
  }

  err = http_service_register_404_handler(captive_portal_error_handler);
  if (err != ESP_OK) {
    goto cleanup_http;
  }

  s_is_running = true;
  ESP_LOGI(TAG, "Captive portal services started at %s", s_portal_path);
  return ESP_OK;

cleanup_http:
  stop_http_server();
cleanup_dns:
  stop_dns_server();
cleanup:
  restore_captive_portal_ap_ip();
  s_portal_handler = NULL;
  s_portal_path[0] = '\0';
  s_portal_url[0] = '\0';
  s_captive_portal_uri[0] = '\0';
  return err;
}

esp_err_t captive_portal_service_stop(void) {
  esp_err_t err = ESP_OK;
  esp_err_t http_err = stop_http_server();
  if (http_err != ESP_OK) {
    err = http_err;
  }

  esp_err_t dns_err = stop_dns_server();
  if (err == ESP_OK && dns_err != ESP_OK) {
    err = dns_err;
  }

  esp_err_t ip_err = restore_captive_portal_ap_ip();
  if (err == ESP_OK && ip_err != ESP_OK) {
    err = ip_err;
  }

  s_is_running = false;
  s_portal_handler = NULL;
  s_portal_path[0] = '\0';
  s_portal_url[0] = '\0';
  s_captive_portal_uri[0] = '\0';
  ESP_LOGI(TAG, "Captive portal services stopped");
  return err;
}

bool captive_portal_service_is_running(void) {
  return s_is_running;
}

static size_t bounded_string_length(const char *value, size_t max_length) {
  size_t length = 0U;
  while (length < max_length && value[length] != '\0') {
    length++;
  }
  return length;
}

static bool captive_portal_uri_requires_redirect(const char *uri) {
  if (uri == NULL) {
    return false;
  }
  for (size_t index = 0; index < CAPTIVE_PORTAL_REDIRECT_TOKEN_COUNT; index++) {
    if (strstr(uri, CAPTIVE_PORTAL_REDIRECT_TOKENS[index]) != NULL) {
      return true;
    }
  }
  return false;
}

static esp_err_t captive_portal_probe_handler(httpd_req_t *req) {
  if (s_portal_handler == NULL) {
    return http_service_send_error(req, HTTP_STATUS_INTERNAL_ERROR_500, "Portal unavailable");
  }
  if (strcmp(req->uri, s_portal_path) == 0) {
    return s_portal_handler(req);
  }
  if (strcmp(req->uri, "/hotspot-detect.html") != 0 &&
      captive_portal_uri_requires_redirect(req->uri)) {
    return captive_portal_redirect_probe_handler(req);
  }
  char body[CAPTIVE_PORTAL_PROBE_BODY_MAX];
  int written = snprintf(
      body,
      sizeof(body),
      "<!doctype html><html><head><meta http-equiv=\"refresh\" content=\"0;url=%s\"></head>"
      "<body><a href=\"%s\">Continue</a></body></html>",
      s_portal_url,
      s_portal_url);
  if (written < 0 || (size_t)written >= sizeof(body)) {
    return http_service_send_error(req, HTTP_STATUS_INTERNAL_ERROR_500, "Portal URL too long");
  }
  ESP_LOGI(TAG, "Probe GET %s -> portal 200 with HTML redirect", req->uri);
  httpd_resp_set_type(req, CAPTIVE_PORTAL_PROBE_CONTENT_TYPE);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, body, written);
}

static esp_err_t captive_portal_redirect_probe_handler(httpd_req_t *req) {
  if (s_portal_handler == NULL) {
    return http_service_send_error(req, HTTP_STATUS_INTERNAL_ERROR_500, "Portal unavailable");
  }
  ESP_LOGI(TAG, "Probe GET %s -> portal 302", req->uri);
  httpd_resp_set_status(req, CAPTIVE_PORTAL_HTTP_STATUS_REDIRECT);
  httpd_resp_set_hdr(req, "Location", s_portal_url);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "Connection", "close");
  return httpd_resp_send(req, CAPTIVE_PORTAL_REDIRECT_BODY, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t captive_portal_api_handler(httpd_req_t *req) {
  char body[CAPTIVE_PORTAL_PROBE_BODY_MAX];
  int written =
      snprintf(body, sizeof(body), "{\"captive\":true,\"user-portal-url\":\"%s\"}", s_portal_url);
  if (written < 0 || (size_t)written >= sizeof(body)) {
    return http_service_send_error(req, HTTP_STATUS_INTERNAL_ERROR_500, "Portal URL too long");
  }
  httpd_resp_set_type(req, CAPTIVE_PORTAL_API_CONTENT_TYPE);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, body, written);
}

static esp_err_t captive_portal_error_handler(httpd_req_t *req, httpd_err_code_t err) {
  (void)err;
  httpd_resp_set_status(req, CAPTIVE_PORTAL_HTTP_STATUS_REDIRECT);
  httpd_resp_set_hdr(req, "Location", s_portal_url);
  httpd_resp_set_hdr(req, "Connection", "close");
  return httpd_resp_send(req, CAPTIVE_PORTAL_REDIRECT_BODY, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t configure_captive_portal_ap_ip(void) {
  s_ap_netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (s_ap_netif == NULL) {
    ESP_LOGE(TAG, "AP netif not found");
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t err = esp_netif_get_ip_info(s_ap_netif, &s_previous_ip_info);
  if (err != ESP_OK) {
    s_ap_netif = NULL;
    return err;
  }
  s_has_previous_ip_info = true;

  esp_netif_ip_info_t portal_ip = s_previous_ip_info;
  err = esp_netif_str_to_ip4(CAPTIVE_PORTAL_GATEWAY_IP, &portal_ip.ip);
  if (err != ESP_OK) {
    return err;
  }
  portal_ip.gw = portal_ip.ip;
  err = esp_netif_str_to_ip4(CAPTIVE_PORTAL_GATEWAY_NETMASK, &portal_ip.netmask);
  if (err != ESP_OK) {
    return err;
  }
  if (portal_ip.ip.addr == s_previous_ip_info.ip.addr &&
      portal_ip.netmask.addr == s_previous_ip_info.netmask.addr) {
    return ESP_OK;
  }

  err = esp_netif_dhcps_stop(s_ap_netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
    return err;
  }
  err = esp_netif_set_ip_info(s_ap_netif, &portal_ip);
  if (err != ESP_OK) {
    esp_netif_dhcps_start(s_ap_netif);
    return err;
  }
  err = esp_netif_dhcps_start(s_ap_netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
    return err;
  }
  ESP_LOGI(TAG, "Captive portal AP gateway set to %s", CAPTIVE_PORTAL_GATEWAY_IP);
  return ESP_OK;
}

static esp_err_t restore_captive_portal_ap_ip(void) {
  if (!s_has_previous_ip_info || s_ap_netif == NULL) {
    s_ap_netif = NULL;
    s_has_previous_ip_info = false;
    return ESP_OK;
  }

  esp_err_t err = esp_netif_dhcps_stop(s_ap_netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
    return err;
  }
  err = esp_netif_set_ip_info(s_ap_netif, &s_previous_ip_info);
  if (err == ESP_OK) {
    err = esp_netif_dhcps_start(s_ap_netif);
    if (err == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
      err = ESP_OK;
  }
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "Restored AP gateway after captive portal");
    s_ap_netif = NULL;
    s_has_previous_ip_info = false;
  } else {
    ESP_LOGE(TAG, "Failed to restore AP gateway: %s", esp_err_to_name(err));
  }
  return err;
}

static esp_err_t set_captive_portal_dhcp_option(void) {
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (netif == NULL) {
    ESP_LOGE(TAG, "AP netif not found");
    return ESP_ERR_INVALID_STATE;
  }

  esp_netif_ip_info_t ip_info = {0};
  esp_err_t err = esp_netif_get_ip_info(netif, &ip_info);
  if (err != ESP_OK || ip_info.ip.addr == 0U) {
    ESP_LOGE(TAG, "AP netif has no usable IP: %s", esp_err_to_name(err));
    return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
  }

  int written = snprintf(
      s_portal_url, sizeof(s_portal_url), "http://" IPSTR "%s", IP2STR(&ip_info.ip), s_portal_path);
  if (written < 0 || (size_t)written >= sizeof(s_portal_url)) {
    return ESP_ERR_INVALID_SIZE;
  }

  written = snprintf(s_captive_portal_uri,
                     sizeof(s_captive_portal_uri),
                     "http://" IPSTR CAPTIVE_PORTAL_API_PATH,
                     IP2STR(&ip_info.ip));
  if (written < 0 || (size_t)written >= sizeof(s_captive_portal_uri)) {
    return ESP_ERR_INVALID_SIZE;
  }

  err = esp_netif_dhcps_stop(netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
    return err;
  }

  err = esp_netif_dhcps_option(netif,
                               ESP_NETIF_OP_SET,
                               ESP_NETIF_CAPTIVEPORTAL_URI,
                               s_captive_portal_uri,
                               strlen(s_captive_portal_uri));
  if (err != ESP_OK) {
    esp_netif_dhcps_start(netif);
    return err;
  }

  err = esp_netif_dhcps_start(netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
    return err;
  }

  ESP_LOGI(TAG, "DHCP captive-portal URI: %s", s_captive_portal_uri);
  return ESP_OK;
}
