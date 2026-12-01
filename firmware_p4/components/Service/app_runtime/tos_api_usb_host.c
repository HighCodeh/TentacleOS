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

#include "tos_api.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host_link_local_rf.h"
#include "tos_app_ctx.h"
#include "usb_app_session.h"
#define USB_API_GATE_MS 1000U
static esp_err_t acquire(bool closing) {
  if (!tos_app_ctx_current() || !tos_app_cap_check(TOS_CAP_USB_HOST))
    return ESP_ERR_NOT_SUPPORTED;
  if (!host_local_rf_lock(USB_API_GATE_MS))
    return ESP_ERR_TIMEOUT;
  if (!closing && tos_api_get()->should_stop()) {
    host_local_rf_unlock();
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}
static int32_t start(const tos_usb_config_t *config, uint32_t *out_session) {
  if (out_session)
    *out_session = 0;
  esp_err_t error = acquire(false);
  if (error != ESP_OK)
    return error;
  error = usb_app_session_start(xTaskGetCurrentTaskHandle(), config, out_session);
  host_local_rf_unlock();
  return error;
}
static int32_t snapshot(uint32_t session, tos_usb_snapshot_t *out_snapshot) {
  esp_err_t error = acquire(true);
  if (error != ESP_OK)
    return error;
  error = usb_app_session_snapshot(xTaskGetCurrentTaskHandle(), session, out_snapshot);
  host_local_rf_unlock();
  return error;
}
static int32_t submit(uint32_t session,
                      const tos_usb_request_t *request,
                      const void *data,
                      uint32_t size,
                      uint32_t *out_ticket) {
  if (out_ticket)
    *out_ticket = 0;
  esp_err_t error = acquire(false);
  if (error != ESP_OK)
    return error;
  error =
      usb_app_session_submit(xTaskGetCurrentTaskHandle(), session, request, data, size, out_ticket);
  host_local_rf_unlock();
  return error;
}
static int32_t collect(uint32_t session,
                       uint32_t ticket,
                       tos_usb_result_t *out_result,
                       void *data,
                       uint32_t capacity) {
  esp_err_t error = acquire(true);
  if (error != ESP_OK)
    return error;
  error = usb_app_session_collect(
      xTaskGetCurrentTaskHandle(), session, ticket, out_result, data, capacity);
  host_local_rf_unlock();
  return error;
}
static int32_t cancel(uint32_t session, uint32_t ticket) {
  esp_err_t error = acquire(true);
  if (error != ESP_OK)
    return error;
  error = usb_app_session_cancel(xTaskGetCurrentTaskHandle(), session, ticket);
  host_local_rf_unlock();
  return error;
}
static int32_t stop(uint32_t session) {
  esp_err_t error = acquire(true);
  if (error != ESP_OK)
    return error;
  error = usb_app_session_stop(xTaskGetCurrentTaskHandle(), session);
  host_local_rf_unlock();
  return error;
}
static int32_t diagnostics(uint32_t session, char *out_stage, uint32_t capacity) {
  esp_err_t error = acquire(true);
  if (error != ESP_OK)
    return error;
  error = usb_app_session_diagnostics(xTaskGetCurrentTaskHandle(), session, out_stage, capacity);
  host_local_rf_unlock();
  return error;
}
const tos_usb_host_api_t tos_usb_host_api_impl = {.start = start,
                                                  .snapshot = snapshot,
                                                  .submit = submit,
                                                  .collect = collect,
                                                  .cancel = cancel,
                                                  .stop = stop,
                                                  .diagnostics = diagnostics};
