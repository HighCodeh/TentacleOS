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

#include "host_link_usb_route.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

#include "host_link.h"
#include "companion_session.h"
#include "spi_protocol.h"
#include "led_control.h"
#include "power_manager.h"
#include "tusb_desc.h"

#define USB_ROUTE_STATUS_SIZE 8U
#define USB_ROUTE_VERSION     1U

static const char *TAG = "HOST_USB_ROUTE";
static atomic_bool s_owned;
static bool s_previous_native;
static bool s_requested_native;
static bool s_pending;
static bool s_stopping;
static esp_err_t s_result = ESP_OK;
static esp_err_t s_failure = ESP_OK;
static esp_err_t s_reported_error = ESP_OK;

static void report_failure(esp_err_t error) {
  if (s_failure == ESP_OK)
    s_failure = error;
  if (s_reported_error != error) {
    s_reported_error = error;
    ESP_LOGW(TAG, "USB route cleanup/request failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
}

static bool unavailable(void) {
  return busb_host_owned() || busb_msc_is_exposed() || busb_voice_is_exposed() ||
         busb_hid_is_exposed();
}

esp_err_t host_usb_route_request(bool native) {
  if (s_pending || s_stopping || unavailable() || usb_mux_result() == ESP_ERR_NOT_FINISHED)
    return ESP_ERR_INVALID_STATE;
  s_failure = ESP_OK;
  s_reported_error = ESP_OK;
  bool was_owned = atomic_load(&s_owned);
  if (!was_owned) {
    s_previous_native = usb_mux_is_native();
    esp_err_t lease_error = power_manager_no_sleep_acquire();
    if (lease_error != ESP_OK) {
      report_failure(lease_error);
      return lease_error;
    }
    atomic_store(&s_owned, true);
  }
  esp_err_t error = usb_mux_request_native(native);
  if (error != ESP_OK) {
    report_failure(error);
    if (!was_owned) {
      if (power_manager_no_sleep_release() == ESP_OK)
        atomic_store(&s_owned, false);
      else
        s_stopping = true;
    }
    return error;
  }
  s_requested_native = native;
  s_pending = true;
  s_result = ESP_ERR_NOT_FINISHED;
  return ESP_OK;
}

void host_usb_route_tick(void) {
  if (!s_pending)
    return;
  esp_err_t error = usb_mux_result();
  if (error == ESP_ERR_NOT_FINISHED)
    return;
  if (error == ESP_OK && s_requested_native)
    error = host_link_cdc_init();
  s_pending = false;
  s_result = error;
  if (error != ESP_OK) {
    s_stopping = true;
    report_failure(error);
  } else if (!s_stopping) {
    ESP_LOGI(TAG, "USB route confirmed: %s", s_requested_native ? "native" : "UART");
    led_signal_info();
  }
}

void host_usb_route_stop(void) {
  if (!atomic_load(&s_owned))
    return;
  s_stopping = true;
  host_usb_route_tick();
  if (s_pending || unavailable())
    return;
  if (s_result == ESP_OK && usb_mux_is_native() == s_previous_native) {
    esp_err_t error = power_manager_no_sleep_release();
    if (error != ESP_OK) {
      report_failure(error);
      return;
    }
    s_stopping = false;
    atomic_store(&s_owned, false);
    return;
  }
  esp_err_t error = usb_mux_request_native(s_previous_native);
  if (error == ESP_OK) {
    s_requested_native = s_previous_native;
    s_pending = true;
  } else {
    report_failure(error);
  }
}

bool host_usb_route_is_active(void) {
  return atomic_load(&s_owned);
}

bool host_usb_route_is_pending(void) {
  return s_pending || s_stopping;
}

esp_err_t host_usb_route_result(void) {
  return s_failure != ESP_OK ? s_failure : s_result;
}

uint8_t host_usb_route_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL)
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_HOST_USB_ROUTE_STATUS) {
    if (request->length != 0 || request->capacity < USB_ROUTE_STATUS_SIZE)
      return SPI_STATUS_INVALID_ARG;
    memset(request->out, 0, USB_ROUTE_STATUS_SIZE);
    request->out[0] = USB_ROUTE_VERSION;
    request->out[1] = usb_mux_is_native();
    request->out[2] = host_usb_route_is_active();
    request->out[3] = host_usb_route_is_pending();
    esp_err_t error = host_usb_route_result();
    memcpy(request->out + 4, &error, sizeof(error));
    request->out_length = USB_ROUTE_STATUS_SIZE;
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_HOST_USB_ROUTE_SET || request->payload == NULL ||
      request->length != 1 || request->payload[0] > 1)
    return SPI_STATUS_INVALID_ARG;
  companion_session_snapshot_t session;
  companion_session_get(&session);
  if (!session.is_exclusive || session.transport != COMPANION_TRANSPORT_WEB ||
      session.state != COMPANION_SESSION_CONNECTED)
    return SPI_STATUS_BUSY;
  if (!host_link_peripherals_are_idle())
    return SPI_STATUS_BUSY;
  return host_usb_route_request(request->payload[0] != 0) == ESP_OK ? SPI_STATUS_OK
                                                                    : SPI_STATUS_BUSY;
}
