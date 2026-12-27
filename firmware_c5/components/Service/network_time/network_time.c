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

#include "network_time.h"

#include <limits.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include "spi_protocol.h"
#define TIME_CATALOG_REGIONS_ONLY
#include "time_catalog.h"
#include "wifi_service.h"

#define NTP_CONFIG_SIZE 4U
#define NTP_VERSION     1U
#define USEC_PER_SECOND INT64_C(1000000)
#define EPOCH_MIN       INT64_C(1735689600)
#define EPOCH_MAX       INT64_C(4102444799)
#define BYTE_BITS       8U

static const char *TAG = "NETWORK_TIME";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_is_enabled;
static bool s_is_active;
static bool s_is_accepting;
static bool s_has_sample;
static uint8_t s_region;
static esp_err_t s_error;
static int64_t s_epoch;
static int64_t s_received_us;

static void synchronized(struct timeval *value);
static void reconcile(bool restart);
static void write_value(uint8_t *out, uint64_t value, size_t length);

// The SPI dispatcher serializes configuration and status; only the SNTP callback is concurrent.
uint8_t network_time_handle(
    uint16_t command, const uint8_t *payload, uint16_t length, uint8_t *out, uint8_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_TIME_NTP_CONFIG) {
    if (length != NTP_CONFIG_SIZE || payload[0] != NTP_VERSION || payload[1] > 1 ||
        payload[2] >= TIME_REGION_COUNT || payload[3] > 1)
      return SPI_STATUS_INVALID_ARG;
    bool changed = s_is_enabled != (payload[1] != 0) || s_region != payload[2] || payload[3] != 0;
    s_is_enabled = payload[1] != 0;
    s_region = payload[2];
    reconcile(changed);
  } else if (command == SPI_ID_TIME_NTP_STATUS && length == 0) {
    reconcile(false);
  } else {
    return SPI_STATUS_UNSUPPORTED;
  }
  memset(out, 0, NETWORK_TIME_STATUS_SIZE);
  out[0] = NTP_VERSION;
  out[1] = s_is_enabled;
  out[2] = s_region;
  out[3] = wifi_service_is_connected();
  out[4] = s_is_active;
  portENTER_CRITICAL(&s_lock);
  bool has_sample = s_has_sample;
  int64_t epoch = s_epoch;
  int64_t received_us = s_received_us;
  portEXIT_CRITICAL(&s_lock);
  int64_t elapsed_us = esp_timer_get_time() - received_us;
  if (has_sample && elapsed_us >= 0 && elapsed_us / USEC_PER_SECOND <= UINT32_MAX) {
    out[5] = 1;
    write_value(out + 8, (uint64_t)(epoch + elapsed_us / USEC_PER_SECOND), sizeof(uint64_t));
    write_value(out + 16, (uint64_t)(elapsed_us / USEC_PER_SECOND), sizeof(uint32_t));
  }
  write_value(out + 20, (uint32_t)s_error, sizeof(uint32_t));
  *out_length = NETWORK_TIME_STATUS_SIZE;
  return SPI_STATUS_OK;
}

static void synchronized(struct timeval *value) {
  if (value == NULL || value->tv_sec < EPOCH_MIN || value->tv_sec > EPOCH_MAX)
    return;
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_lock);
  if (s_is_accepting) {
    s_epoch = value->tv_sec;
    s_received_us = now;
    s_has_sample = true;
  }
  portEXIT_CRITICAL(&s_lock);
}

static void reconcile(bool restart) {
  bool should_run = s_is_enabled && wifi_service_is_connected();
  if (s_is_active && (restart || !should_run)) {
    portENTER_CRITICAL(&s_lock);
    s_is_accepting = false;
    s_has_sample = false;
    portEXIT_CRITICAL(&s_lock);
    esp_netif_sntp_deinit();
    s_is_active = false;
  }
  if (!should_run) {
    s_error = ESP_OK;
    return;
  }
  if (s_is_active)
    return;
  esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(TIME_REGIONS[s_region].server);
  config.start = false;
  config.wait_for_sync = false;
  config.sync_cb = synchronized;
  s_error = esp_netif_sntp_init(&config);
  if (s_error == ESP_OK) {
    portENTER_CRITICAL(&s_lock);
    s_is_accepting = true;
    portEXIT_CRITICAL(&s_lock);
    s_error = esp_netif_sntp_start();
    if (s_error == ESP_OK) {
      s_is_active = true;
      ESP_LOGI(TAG, "Automatic time synchronization started");
      return;
    }
    portENTER_CRITICAL(&s_lock);
    s_is_accepting = false;
    s_has_sample = false;
    portEXIT_CRITICAL(&s_lock);
    esp_netif_sntp_deinit();
  }
  ESP_LOGW(TAG, "SNTP startup failed: %s", esp_err_to_name(s_error));
}

static void write_value(uint8_t *out, uint64_t value, size_t length) {
  for (size_t index = 0; index < length; ++index)
    out[index] = (uint8_t)(value >> (BYTE_BITS * index));
}
