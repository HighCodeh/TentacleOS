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

#include "connection_settings.h"

#include <string.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#include "bluetooth_service.h"
#include "config_sync.h"
#include "led_control.h"
#include "sys_prio.h"
#include "tos_storage_paths.h"
#include "wifi_service.h"
#include "spi_bridge.h"

#define SETTINGS_STACK_SIZE   4096
#define RADIO_FRESH_US        3000000LL
#define RADIO_QUERY_MS        750U
#define RADIO_VERIFY_ATTEMPTS 5U
#define RADIO_VERIFY_DELAY_MS 100U
#define WIFI_SSID_MAX         32

static const char *TAG = "CONNECTION_SETTINGS";

typedef struct {
  connection_settings_kind_t kind;
  bool is_deferred;
  union {
    tos_config_wifi_t wifi;
    tos_config_ble_t ble;
    char region[WIFI_REGION_CODE_SIZE];
  } config;
} connection_settings_request_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static connection_settings_status_t s_status;
static connection_settings_radio_state_t s_radios;
static int64_t s_radios_observed_at;
static uint32_t s_radio_generation;
static wifi_region_state_t s_region;
static esp_err_t s_region_error = ESP_ERR_INVALID_STATE;
static int64_t s_region_observed_at;
static uint32_t s_region_generation;

static esp_err_t
request(connection_settings_kind_t kind, const void *config, size_t size, bool is_deferred);
static void apply_task(void *argument);
static esp_err_t apply_wifi(const tos_config_wifi_t *config);
static esp_err_t apply_ble(const tos_config_ble_t *config);

void connection_settings_get_radios(connection_settings_radio_state_t *out_state) {
  if (!out_state)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_state = s_radios;
  int64_t observed_at = s_radios_observed_at;
  portEXIT_CRITICAL(&s_lock);
  if (!observed_at || esp_timer_get_time() - observed_at >= RADIO_FRESH_US) {
    out_state->is_known = false;
    out_state->error = ESP_ERR_TIMEOUT;
  }
}

esp_err_t connection_settings_refresh_radios(void) {
  portENTER_CRITICAL(&s_lock);
  uint32_t generation = s_radio_generation;
  portEXIT_CRITICAL(&s_lock);
  spi_header_t header = {0};
  uint8_t reply[sizeof(spi_system_status_t) + 1] = {0};
  esp_err_t error = spi_bridge_send_command(
      SPI_ID_SYSTEM_STATUS, NULL, 0, &header, reply, sizeof(reply), RADIO_QUERY_MS);
  spi_system_status_t state = {0};
  if (error == ESP_OK) {
    if (header.length != sizeof(state))
      error = ESP_ERR_INVALID_RESPONSE;
    else {
      memcpy(&state, reply, sizeof(state));
      if (state.wifi_active > 1 || state.wifi_connected > 1 || state.bt_running > 1 ||
          state.bt_initialized > 1 || (state.bt_running && !state.bt_initialized) ||
          (state.wifi_connected && !state.wifi_active))
        error = ESP_ERR_INVALID_RESPONSE;
    }
  }
  portENTER_CRITICAL(&s_lock);
  if (generation == s_radio_generation) {
    s_radios.is_known = error == ESP_OK;
    s_radios.error = error;
    if (error == ESP_OK) {
      s_radios.wifi_on = state.wifi_active != 0;
      s_radios.wifi_connected = state.wifi_connected != 0;
      s_radios.ble_on = state.bt_initialized != 0;
      s_radios.ble_ready = state.bt_running != 0;
      s_radios_observed_at = esp_timer_get_time();
    }
  } else
    error = ESP_ERR_INVALID_STATE;
  portEXIT_CRITICAL(&s_lock);
  return error;
}

esp_err_t connection_settings_get_region(wifi_region_state_t *out_state) {
  if (out_state == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  *out_state = s_region;
  esp_err_t error = s_region_error;
  int64_t observed_at = s_region_observed_at;
  portEXIT_CRITICAL(&s_lock);
  if (error == ESP_OK && (!observed_at || esp_timer_get_time() - observed_at >= RADIO_FRESH_US))
    error = ESP_ERR_TIMEOUT;
  if (error != ESP_OK)
    memset(out_state, 0, sizeof(*out_state));
  return error;
}

esp_err_t connection_settings_refresh_region(void) {
  portENTER_CRITICAL(&s_lock);
  uint32_t generation = s_region_generation;
  portEXIT_CRITICAL(&s_lock);
  wifi_region_state_t state = {0};
  esp_err_t error = wifi_service_get_region(&state);
  portENTER_CRITICAL(&s_lock);
  if (generation == s_region_generation) {
    s_region_error = error;
    if (error == ESP_OK) {
      s_region = state;
      s_region_observed_at = esp_timer_get_time();
    }
  } else {
    error = ESP_ERR_INVALID_STATE;
  }
  portEXIT_CRITICAL(&s_lock);
  return error;
}

esp_err_t connection_settings_request_region(const char *code) {
  if (wifi_region_find(code) == WIFI_REGION_NOT_FOUND)
    return ESP_ERR_INVALID_ARG;
  return request(CONNECTION_SETTINGS_REGION, code, WIFI_REGION_CODE_SIZE, false);
}

esp_err_t connection_settings_validate_wifi(const tos_config_wifi_t *config) {
  if (config == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t name_len = strnlen(config->ap.ssid, sizeof(config->ap.ssid));
  size_t password_len = strnlen(config->ap.password, sizeof(config->ap.password));
  if (name_len == 0 || name_len > WIFI_SSID_MAX ||
      (password_len != 0 && (password_len < CONNECTION_SETTINGS_PASSWORD_MIN ||
                             password_len > CONNECTION_SETTINGS_PASSWORD_MAX)) ||
      config->ap.max_conn < 1 || config->ap.max_conn > CONNECTION_SETTINGS_WIFI_MAX_CLIENTS ||
      config->deauth_type >= TOS_CONFIG_WIFI_DEAUTH_TYPE_COUNT)
    return ESP_ERR_INVALID_ARG;
  return ESP_OK;
}

esp_err_t connection_settings_validate_ble(const tos_config_ble_t *config) {
  if (config == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t length = strnlen(config->name, sizeof(config->name));
  if (length == 0 || length > CONNECTION_SETTINGS_NAME_MAX || config->max_conn < 1 ||
      config->max_conn > CONNECTION_SETTINGS_BLE_MAX_CLIENTS)
    return ESP_ERR_INVALID_ARG;
  return ESP_OK;
}

esp_err_t connection_settings_request_wifi(const tos_config_wifi_t *config) {
  esp_err_t error = connection_settings_validate_wifi(config);
  return error == ESP_OK ? request(CONNECTION_SETTINGS_WIFI, config, sizeof(*config), false)
                         : error;
}

esp_err_t connection_settings_store_wifi(const tos_config_wifi_t *config) {
  esp_err_t error = connection_settings_validate_wifi(config);
  return error == ESP_OK ? request(CONNECTION_SETTINGS_WIFI, config, sizeof(*config), true) : error;
}

esp_err_t connection_settings_store_ble(const tos_config_ble_t *config) {
  esp_err_t error = connection_settings_validate_ble(config);
  return error == ESP_OK ? request(CONNECTION_SETTINGS_BLE, config, sizeof(*config), true) : error;
}

esp_err_t connection_settings_request_ble(const tos_config_ble_t *config) {
  esp_err_t error = connection_settings_validate_ble(config);
  return error == ESP_OK ? request(CONNECTION_SETTINGS_BLE, config, sizeof(*config), false) : error;
}

void connection_settings_get_status(connection_settings_status_t *out_status) {
  if (out_status == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  *out_status = s_status;
  portEXIT_CRITICAL(&s_lock);
}

void connection_settings_get_config(tos_config_wifi_t *out_wifi, tos_config_ble_t *out_ble) {
  portENTER_CRITICAL(&s_lock);
  if (out_wifi != NULL)
    *out_wifi = g_config_wifi;
  if (out_ble != NULL)
    *out_ble = g_config_ble;
  portEXIT_CRITICAL(&s_lock);
}

static esp_err_t
request(connection_settings_kind_t kind, const void *config, size_t size, bool is_deferred) {
  portENTER_CRITICAL(&s_lock);
  if (s_status.is_busy) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_status.is_busy = true;
  if (kind == CONNECTION_SETTINGS_REGION) {
    ++s_region_generation;
    s_region_error = ESP_ERR_INVALID_STATE;
  } else if (!is_deferred) {
    ++s_radio_generation;
    s_radios.is_known = false;
  }
  s_status.has_result = false;
  s_status.is_applied = false;
  s_status.kind = kind;
  portEXIT_CRITICAL(&s_lock);
  esp_err_t error = ESP_ERR_NO_MEM;
  connection_settings_request_t *pending =
      heap_caps_calloc(1, sizeof(*pending), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (pending == NULL) {
    ESP_LOGE(TAG, "Cannot allocate settings request");
    goto cleanup;
  }
  pending->kind = kind;
  pending->is_deferred = is_deferred;
  memcpy(&pending->config, config, size);
  if (xTaskCreatePinnedToCoreWithCaps(apply_task,
                                      "radio_settings",
                                      SETTINGS_STACK_SIZE,
                                      pending,
                                      SYS_PRIO_SERVICE_LO,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create settings worker");
    goto cleanup;
  }
  return ESP_OK;
cleanup:
  free(pending);
  portENTER_CRITICAL(&s_lock);
  s_status.is_busy = false;
  s_status.has_result = true;
  s_status.error = error;
  ++s_status.revision;
  portEXIT_CRITICAL(&s_lock);
  led_signal_error();
  return error;
}

static esp_err_t apply_wifi(const tos_config_wifi_t *config) {
  return wifi_service_save_ap_config(config->ap.ssid,
                                     config->ap.password,
                                     (uint8_t)config->ap.max_conn,
                                     config->ap.ip_addr,
                                     config->enabled);
}

static esp_err_t apply_ble(const tos_config_ble_t *config) {
  esp_err_t error = bluetooth_service_deinit();
  if (error == ESP_OK)
    error = bluetooth_service_save_announce_config(config->name, config->max_conn);
  if (error == ESP_OK && config->enabled)
    error = bluetooth_service_start();
  if (error == ESP_OK && config->enabled && config->advertising)
    error = bluetooth_service_start_advertising();
  if (error != ESP_OK && config->enabled)
    (void)bluetooth_service_deinit();
  return error;
}

static void apply_task(void *argument) {
  connection_settings_request_t *pending = argument;
  bool is_region = pending->kind == CONNECTION_SETTINGS_REGION;
  bool is_wifi = pending->kind == CONNECTION_SETTINGS_WIFI;
  wifi_region_state_t region = {0};
  bool is_deferred = pending->is_deferred;
  esp_err_t error = is_region     ? wifi_service_set_region(pending->config.region, &region)
                    : is_deferred ? ESP_OK
                                  : (is_wifi ? apply_wifi(&pending->config.wifi)
                                             : apply_ble(&pending->config.ble));
  if (is_region) {
    portENTER_CRITICAL(&s_lock);
    ++s_region_generation;
    s_region_error = error;
    if (error == ESP_OK) {
      s_region = region;
      s_region_observed_at = esp_timer_get_time();
    }
    portEXIT_CRITICAL(&s_lock);
  } else if (error == ESP_OK && !is_deferred) {
    bool expected = is_wifi ? pending->config.wifi.enabled : pending->config.ble.enabled;
    for (uint32_t attempt = 0; attempt < RADIO_VERIFY_ATTEMPTS; ++attempt) {
      error = connection_settings_refresh_radios();
      connection_settings_radio_state_t actual;
      connection_settings_get_radios(&actual);
      bool matches = is_wifi ? actual.wifi_on == expected
                             : (expected ? actual.ble_on && actual.ble_ready : !actual.ble_on);
      if (error == ESP_OK && actual.is_known && matches)
        break;
      if (error == ESP_OK)
        error = ESP_ERR_INVALID_STATE;
      if (attempt + 1 < RADIO_VERIFY_ATTEMPTS)
        vTaskDelay(pdMS_TO_TICKS(RADIO_VERIFY_DELAY_MS));
    }
  } else if (!is_deferred) {
    (void)connection_settings_refresh_radios();
  }
  bool is_applied = error == ESP_OK && !is_deferred;
  if (error == ESP_OK && is_deferred && !is_region) {
    if (is_wifi)
      pending->config.wifi.ap.enabled = pending->config.wifi.enabled;
    error = is_wifi ? tos_config_save_wifi_snapshot(&pending->config.wifi)
                    : tos_config_save_ble_snapshot(&pending->config.ble);
    if (error == ESP_OK) {
      portENTER_CRITICAL(&s_lock);
      if (is_wifi)
        g_config_wifi = pending->config.wifi;
      else
        g_config_ble = pending->config.ble;
      portEXIT_CRITICAL(&s_lock);
    }
  } else if (is_applied && !is_region) {
    portENTER_CRITICAL(&s_lock);
    if (is_wifi) {
      g_config_wifi = pending->config.wifi;
      g_config_wifi.ap.enabled = g_config_wifi.enabled;
    } else {
      g_config_ble = pending->config.ble;
    }
    portEXIT_CRITICAL(&s_lock);
    error = tos_config_save(is_wifi ? TOS_PATH_CONFIG_WIFI : TOS_PATH_CONFIG_BLE,
                            is_wifi ? "wifi" : "ble");
    if (error == ESP_OK && is_wifi) {
      esp_err_t sync_error = config_sync_push(SPI_CFG_WIFI_AP);
      if (sync_error != ESP_OK)
        ESP_LOGW(
            TAG, "Wi-Fi settings saved locally; C5 sync deferred: %s", esp_err_to_name(sync_error));
    }
  }
  memset(&pending->config, 0, sizeof(pending->config));
  free(pending);
  if (error == ESP_OK) {
    ESP_LOGI(TAG,
             "%s settings %s",
             is_region ? "Wi-Fi region"
             : is_wifi ? "Wi-Fi"
                       : "Bluetooth",
             is_deferred ? "saved for next restart" : "applied and saved");
    led_signal_info();
  } else {
    ESP_LOGE(TAG,
             "%s settings %s: %s",
             is_region ? "Wi-Fi region"
             : is_wifi ? "Wi-Fi"
                       : "Bluetooth",
             is_applied || is_deferred ? "save failed" : "apply failed",
             esp_err_to_name(error));
    led_signal_error();
  }
  portENTER_CRITICAL(&s_lock);
  s_status.error = error;
  s_status.is_applied = is_applied;
  s_status.has_result = true;
  ++s_status.revision;
  s_status.is_busy = false;
  portEXIT_CRITICAL(&s_lock);
  vTaskDeleteWithCaps(NULL);
}
