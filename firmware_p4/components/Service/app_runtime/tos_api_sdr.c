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

#include "tos_api_sdr.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tos_api.h"
#include "tos_app_ctx.h"
#include "host_link_local_rf.h"
#include "sdr_service.h"
#define GATE_MS      1000U
#define STOP_POLL_MS 10U
static void *s_owner;
_Static_assert(sizeof(tos_sdr_config_t) == sizeof(sdr_config_t), "SDR config ABI");
_Static_assert(sizeof(tos_sdr_snapshot_t) == sizeof(sdr_snapshot_t), "SDR snapshot ABI");
_Static_assert(offsetof(tos_sdr_snapshot_t, bins) == offsetof(sdr_snapshot_t, bins),
               "SDR bins ABI");
static esp_err_t gate(bool opening) {
  if (!tos_app_ctx_current() || !tos_app_cap_check(TOS_CAP_USB_HOST) ||
      !tos_app_cap_check(TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  if (!host_local_rf_is_ready() || !host_local_rf_lock(GATE_MS))
    return ESP_ERR_TIMEOUT;
  if ((opening && (s_owner || tos_api_get()->should_stop())) ||
      (!opening && s_owner != xTaskGetCurrentTaskHandle())) {
    host_local_rf_unlock();
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}
static esp_err_t start(const tos_sdr_config_t *config) {
  if (!config)
    return ESP_ERR_INVALID_ARG;
  esp_err_t ret = gate(true);
  if (ret != ESP_OK)
    return ret;
  sdr_config_t native;
  memcpy(&native, config, sizeof(native));
  ret = sdr_service_start(&native);
  if (ret == ESP_OK)
    s_owner = xTaskGetCurrentTaskHandle();
  host_local_rf_unlock();
  return ret;
}
static esp_err_t configure(const tos_sdr_config_t *config) {
  if (!config)
    return ESP_ERR_INVALID_ARG;
  esp_err_t ret = gate(false);
  if (ret != ESP_OK)
    return ret;
  sdr_config_t native;
  memcpy(&native, config, sizeof(native));
  ret = tos_api_get()->should_stop() ? ESP_ERR_INVALID_STATE : sdr_service_configure(&native);
  host_local_rf_unlock();
  return ret;
}
static esp_err_t get(tos_sdr_snapshot_t *out) {
  if (!out)
    return ESP_ERR_INVALID_ARG;
  esp_err_t ret = gate(false);
  if (ret != ESP_OK)
    return ret;
  sdr_snapshot_t native;
  sdr_service_get(&native);
  memcpy(out, &native, sizeof(*out));
  host_local_rf_unlock();
  return ESP_OK;
}
static void stop_owned(void) {
  sdr_service_stop();
  while (sdr_service_running())
    vTaskDelay(pdMS_TO_TICKS(STOP_POLL_MS));
  s_owner = NULL;
}
static esp_err_t stop(void) {
  esp_err_t ret = gate(false);
  if (ret != ESP_OK)
    return ret;
  stop_owned();
  host_local_rf_unlock();
  return ESP_OK;
}
void tos_api_sdr_cancel_owner(void *owner) {
  if (!owner || !host_local_rf_is_ready())
    return;
  while (!host_local_rf_lock(GATE_MS))
    vTaskDelay(pdMS_TO_TICKS(STOP_POLL_MS));
  if (s_owner == owner)
    stop_owned();
  host_local_rf_unlock();
}
const tos_sdr_api_t tos_sdr_api_impl = {
    .start = start, .configure = configure, .get = get, .stop = stop};
