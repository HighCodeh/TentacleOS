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

#include "nfc_config_service.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "highboy_nfc.h"
#include "led_control.h"
#include "nfc_poller.h"
#include "power_manager.h"
#include "rf_frontend.h"
#include "sys_prio.h"

#define CONFIG_GUARD_SLOW_US   5000U
#define CONFIG_GUARD_NORMAL_US 1000U
#define CONFIG_GUARD_FAST_US   0U

#define CONFIG_STACK_BYTES 4096U
#define CONFIG_POLL_MS     50U
#define CONFIG_RETRY_MS    100U

static const char *TAG = "NFC_CONFIG";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static const void *s_owner;
static nfc_config_status_t s_status;
static nfc_config_operation_t s_operation;
static bool s_pending;
static bool s_cancel;

static void worker(void *argument);
static bool cancelled(void);
static void publish(const nfc_config_status_t *status);
static void read_timing(nfc_config_status_t *status);
static esp_err_t diagnose(nfc_config_status_t *status);

esp_err_t nfc_config_service_start(const void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_status.running) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_owner = owner;
  s_status = (nfc_config_status_t){.running = true, .busy = true};
  s_pending = false;
  s_cancel = false;
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(worker,
                              "nfc_config",
                              CONFIG_STACK_BYTES,
                              NULL,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_status.running = false;
    s_status.busy = false;
    s_status.error = ESP_ERR_NO_MEM;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Cannot allocate configuration worker");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t nfc_config_service_request(const void *owner, nfc_config_operation_t operation) {
  if (owner == NULL || operation < 0 || operation >= NFC_CONFIG_OPERATION_COUNT)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool accepted = owner == s_owner && s_status.running && s_status.ready && !s_status.busy &&
                  !s_cancel && !s_pending;
  if (accepted) {
    s_operation = operation;
    s_pending = true;
    s_status.busy = true;
  }
  portEXIT_CRITICAL(&s_lock);
  return accepted ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t nfc_config_service_stop(const void *owner) {
  portENTER_CRITICAL(&s_lock);
  bool accepted = owner != NULL && owner == s_owner;
  if (accepted && s_status.running) {
    s_cancel = true;
    s_status.stopping = true;
  }
  portEXIT_CRITICAL(&s_lock);
  return accepted ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t nfc_config_service_status(const void *owner, nfc_config_status_t *out_status) {
  if (owner == NULL || out_status == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool accepted = owner == s_owner;
  if (accepted)
    *out_status = s_status;
  portEXIT_CRITICAL(&s_lock);
  return accepted ? ESP_OK : ESP_ERR_INVALID_STATE;
}

bool nfc_config_service_is_active(const void *owner) {
  portENTER_CRITICAL(&s_lock);
  bool active = s_status.running && (owner == NULL || owner == s_owner);
  portEXIT_CRITICAL(&s_lock);
  return active;
}

static bool cancelled(void) {
  portENTER_CRITICAL(&s_lock);
  bool cancel = s_cancel;
  portEXIT_CRITICAL(&s_lock);
  return cancel;
}

static void publish(const nfc_config_status_t *status) {
  portENTER_CRITICAL(&s_lock);
  s_status = *status;
  s_status.stopping |= s_cancel && s_status.running;
  portEXIT_CRITICAL(&s_lock);
}

static void read_timing(nfc_config_status_t *status) {
  nfc_poller_timing_t timing = nfc_poller_get_timing();
  status->guard_time_us = timing.guard_time_us;
  status->fdt_min_us = timing.fdt_min_us;
  status->validate_fdt = timing.validate_fdt;
}

static esp_err_t diagnose(nfc_config_status_t *status) {
  status->diagnostic_valid = false;
  esp_err_t error = highboy_nfc_ping(&status->identity);
  bool temporary = !status->field_on;
  bool attempted = error == ESP_OK && temporary;
  if (attempted)
    error = highboy_nfc_field_on();
  if (error == ESP_OK)
    error = highboy_nfc_measure_amplitude_checked(&status->amplitude);
  if (error == ESP_OK)
    error = highboy_nfc_get_regulator(
        &status->regulator_mv, &status->current_limit, &status->manual_regulator, NULL);
  if (attempted) {
    esp_err_t off_error = highboy_nfc_field_off();
    if (off_error != ESP_OK) {
      status->stopping = true;
      error = off_error;
    }
  }
  status->diagnostic_valid = error == ESP_OK;
  return error;
}

static void worker(void *argument) {
  (void)argument;
  nfc_config_status_t status = {.running = true, .busy = true};
  bool lease = false, reserved = false, attempted = false;
  esp_err_t error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  lease = true;
  error = rf_frontend_reserve(RF_FRONTEND_NFC_13MHZ);
  if (error != ESP_OK)
    goto cleanup;
  reserved = true;
  highboy_nfc_config_t config = HIGHBOY_NFC_CONFIG_DEFAULT();
  attempted = true;
  error = highboy_nfc_init(&config);
  if (error == ESP_OK)
    error = highboy_nfc_field_off();
  if (error != ESP_OK)
    goto cleanup;
  read_timing(&status);
  status.ready = true;
  status.busy = false;
  publish(&status);
  while (!cancelled()) {
    portENTER_CRITICAL(&s_lock);
    bool pending = s_pending;
    nfc_config_operation_t operation = s_operation;
    s_pending = false;
    portEXIT_CRITICAL(&s_lock);
    if (!pending) {
      vTaskDelay(pdMS_TO_TICKS(CONFIG_POLL_MS));
      continue;
    }
    status.busy = true;
    publish(&status);
    if (operation >= NFC_CONFIG_POLL_SLOW && operation <= NFC_CONFIG_POLL_FAST) {
      uint32_t guard_us = operation == NFC_CONFIG_POLL_SLOW     ? CONFIG_GUARD_SLOW_US
                          : operation == NFC_CONFIG_POLL_NORMAL ? CONFIG_GUARD_NORMAL_US
                                                                : CONFIG_GUARD_FAST_US;
      nfc_poller_set_timing(guard_us, 0, false);
      read_timing(&status);
      error = ESP_OK;
    } else if (operation == NFC_CONFIG_DIAGNOSTIC)
      error = diagnose(&status);
    else if (operation == NFC_CONFIG_REGULATOR_AUTO) {
      status.diagnostic_valid = false;
      error = highboy_nfc_adjust_regulator_auto();
    } else {
      bool on = operation == NFC_CONFIG_FIELD_ON;
      error = on ? highboy_nfc_field_on() : highboy_nfc_field_off();
      if (error == ESP_OK)
        status.field_on = on;
      else
        status.stopping = true;
    }
    status.error = error;
    status.revision++;
    status.busy = false;
    publish(&status);
    if (error == ESP_OK) {
      ESP_LOGI(TAG, "Configuration operation complete");
      led_signal_info();
    } else {
      ESP_LOGW(TAG, "Configuration operation failed: %s", esp_err_to_name(error));
      led_signal_warning();
    }
    if (status.stopping)
      break;
  }
cleanup:
  if (!status.ready && error != ESP_OK) {
    ESP_LOGW(TAG, "Configuration start failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  status.error = error;
  status.ready = false;
  status.busy = true;
  status.stopping = true;
  publish(&status);
  esp_err_t reported = ESP_OK;
  while (attempted || reserved || lease) {
    esp_err_t cleanup_error = ESP_OK;
    if (attempted) {
      cleanup_error = highboy_nfc_field_off();
      if (cleanup_error == ESP_OK) {
        attempted = false;
        status.field_on = false;
      }
    } else if (reserved) {
      cleanup_error = rf_frontend_unreserve(RF_FRONTEND_NFC_13MHZ);
      if (cleanup_error == ESP_OK)
        reserved = false;
    } else {
      cleanup_error = power_manager_no_sleep_release();
      if (cleanup_error == ESP_OK)
        lease = false;
    }
    if (cleanup_error != ESP_OK) {
      status.error = cleanup_error;
      publish(&status);
      if (reported != cleanup_error) {
        reported = cleanup_error;
        ESP_LOGW(TAG, "Cleanup pending: %s", esp_err_to_name(cleanup_error));
        led_signal_warning();
      }
      vTaskDelay(pdMS_TO_TICKS(CONFIG_RETRY_MS));
    }
  }
  status.running = false;
  status.busy = false;
  status.stopping = false;
  publish(&status);
  vTaskDelete(NULL);
}
