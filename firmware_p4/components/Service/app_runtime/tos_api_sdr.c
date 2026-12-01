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
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdr_spectrum.h"
#include "host_link_local_rf.h"
#include "tos_app_ctx.h"
#define SDR_API_GATE_MS 1000U
static esp_err_t start(uint32_t *out_session) {
  if (out_session == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_session = 0;
  if (!tos_app_ctx_current() || !tos_app_cap_check(TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  if (tos_api_get()->should_stop())
    return ESP_ERR_INVALID_STATE;
  if (!host_local_rf_lock(SDR_API_GATE_MS))
    return ESP_ERR_TIMEOUT;
  esp_err_t result = tos_api_get()->should_stop()
                         ? ESP_ERR_INVALID_STATE
                         : sdr_spectrum_start(xTaskGetCurrentTaskHandle(), out_session);
  host_local_rf_unlock();
  return result;
}
static esp_err_t poll(uint32_t session, tos_sdr_frame_t *out_frame) {
  if (out_frame == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_frame, 0, sizeof(*out_frame));
  if (!tos_app_ctx_current() || !tos_app_cap_check(TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  sdr_spectrum_frame_t frame;
  esp_err_t error = sdr_spectrum_poll(xTaskGetCurrentTaskHandle(), session, &frame);
  if (error == ESP_OK) {
    out_frame->state = frame.state;
    out_frame->sequence = frame.sequence;
    out_frame->sample_rate_hz = frame.sample_rate_hz;
    out_frame->center_hz = frame.center_hz;
    out_frame->error = frame.error;
    memcpy(out_frame->dbfs, frame.dbfs, sizeof(out_frame->dbfs));
  }
  return error;
}
static esp_err_t stop(uint32_t session) {
  if (!tos_app_ctx_current() || !tos_app_cap_check(TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  return sdr_spectrum_stop(xTaskGetCurrentTaskHandle(), session);
}
static esp_err_t diagnostics(uint32_t session, char *out_stage, uint32_t capacity) {
  if (!tos_app_ctx_current() || !tos_app_cap_check(TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  return sdr_spectrum_diagnostics(xTaskGetCurrentTaskHandle(), session, out_stage, capacity);
}
const tos_sdr_api_t tos_sdr_api_impl = {
    .start = start, .poll = poll, .stop = stop, .diagnostics = diagnostics};
