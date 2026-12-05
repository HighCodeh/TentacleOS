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

#include "tos_api_wardrive.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tos_api.h"
#include "tos_app_ctx.h"
#include "host_link_local_rf.h"
#include "wardrive.h"
#define WARD_GATE_MS      1000U
#define WARD_STOP_POLL_MS 20U
static void *s_owner;
static esp_err_t ward_gate(bool opening) {
  if (!tos_app_ctx_current() ||
      !tos_app_cap_check(TOS_CAP_RADIO_RX | TOS_CAP_USB_HOST | TOS_CAP_FS_WRITE))
    return ESP_ERR_NOT_SUPPORTED;
  if (!host_local_rf_is_ready() || !host_local_rf_lock(WARD_GATE_MS))
    return ESP_ERR_TIMEOUT;
  if ((opening && (s_owner || wardrive_is_running() || tos_api_get()->should_stop())) ||
      (!opening && s_owner != xTaskGetCurrentTaskHandle())) {
    host_local_rf_unlock();
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}
static esp_err_t ward_start(uint8_t band) {
  if (band > 2)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = ward_gate(true);
  if (err != ESP_OK)
    return err;
  err = wardrive_start_with_gps(band, WARDRIVE_GPS_USB);
  if (err == ESP_OK)
    s_owner = xTaskGetCurrentTaskHandle();
  host_local_rf_unlock();
  return err;
}
static esp_err_t ward_get(tos_wardrive_snapshot_t *out) {
  if (!out)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = ward_gate(false);
  if (err != ESP_OK)
    return err;
  wardrive_status_t st;
  wardrive_get_status(&st);
  memset(out, 0, sizeof(*out));
#define COPY(field) out->field = st.field
  COPY(running);
  COPY(stopping);
  COPY(paused);
  COPY(scanning);
  COPY(gps_online);
  COPY(has_fix);
  COPY(storage_ok);
  COPY(band);
  COPY(satellites);
  COPY(visible);
  COPY(elapsed_s);
  COPY(cycles);
  COPY(observations);
  COPY(unique);
  COPY(saved);
  COPY(located);
  COPY(buffered);
  COPY(dropped);
  COPY(gps_bytes);
  COPY(checksum_errors);
  COPY(scan_errors);
  COPY(storage_errors);
  COPY(radio_error);
  COPY(storage_error);
  COPY(gps_error);
#undef COPY
  out->usb_state = st.usb.state;
  out->usb_dropped = st.usb.dropped;
  strlcpy(out->detail, st.usb.detail, sizeof(out->detail));
  strlcpy(out->path, st.path, sizeof(out->path));
  if (st.has_fix) {
    out->latitude_e7 = (int32_t)(st.fix.latitude * 10000000.0);
    out->longitude_e7 = (int32_t)(st.fix.longitude * 10000000.0);
    out->hdop_tenth = (uint16_t)(st.fix.hdop * 10.0);
  }
  for (unsigned i = 0; i < TOS_WARDRIVE_ROWS; i++) {
    strlcpy(out->rows[i].ssid, st.rows[i].ssid, sizeof(out->rows[i].ssid));
    out->rows[i].rssi = st.rows[i].rssi;
    out->rows[i].channel = st.rows[i].channel;
    out->rows[i].auth = st.rows[i].auth;
    out->rows[i].located = st.rows[i].located;
  }
  if (!st.running)
    s_owner = NULL;
  host_local_rf_unlock();
  return ESP_OK;
}
static esp_err_t ward_pause(bool paused) {
  esp_err_t err = ward_gate(false);
  if (err != ESP_OK)
    return err;
  if (tos_api_get()->should_stop())
    err = ESP_ERR_INVALID_STATE;
  else
    wardrive_pause(paused);
  host_local_rf_unlock();
  return err;
}
static esp_err_t ward_stop(void) {
  esp_err_t err = ward_gate(false);
  if (err != ESP_OK)
    return err;
  wardrive_stop();
  host_local_rf_unlock();
  return ESP_OK;
}
void tos_api_wardrive_cancel_owner(void *owner) {
  if (!owner || !host_local_rf_is_ready())
    return;
  while (!host_local_rf_lock(WARD_GATE_MS))
    vTaskDelay(pdMS_TO_TICKS(WARD_STOP_POLL_MS));
  if (s_owner == owner) {
    wardrive_stop();
    while (wardrive_is_running())
      vTaskDelay(pdMS_TO_TICKS(WARD_STOP_POLL_MS));
    s_owner = NULL;
  }
  host_local_rf_unlock();
}
const tos_wardrive_api_t tos_wardrive_api_impl = {
    .start = ward_start, .get = ward_get, .pause = ward_pause, .stop = ward_stop};
