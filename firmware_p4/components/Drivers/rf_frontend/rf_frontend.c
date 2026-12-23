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

#include "rf_frontend.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "RF_FRONTEND";

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static rf_frontend_mode_t s_mode = RF_FRONTEND_IDLE;
static rf_frontend_mode_t s_reserved_mode = RF_FRONTEND_IDLE;
static void *s_reservation_owner;
static bool s_is_lf_shutting_down;

esp_err_t rf_frontend_claim(rf_frontend_mode_t mode) {
  if (mode <= RF_FRONTEND_IDLE || mode >= RF_FRONTEND_COUNT) {
    return ESP_ERR_INVALID_ARG;
  }
  esp_err_t result = ESP_OK;
  void *task = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&s_lock);
  if ((s_is_lf_shutting_down && mode == RF_FRONTEND_LF_125KHZ) ||
      (s_reservation_owner != NULL && (s_reservation_owner != task || s_reserved_mode != mode)) ||
      (s_mode != RF_FRONTEND_IDLE && s_mode != mode)) {
    result = ESP_ERR_INVALID_STATE;
  } else {
    s_mode = mode;
  }
  portEXIT_CRITICAL(&s_lock);
  if (result != ESP_OK) {
    ESP_LOGD(TAG, "Shared antenna is busy");
  }
  return result;
}

void rf_frontend_release(rf_frontend_mode_t mode) {
  void *task = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&s_lock);
  if (s_mode == mode && (s_reservation_owner == NULL || s_reservation_owner == task)) {
    s_mode = RF_FRONTEND_IDLE;
  }
  portEXIT_CRITICAL(&s_lock);
}

void rf_frontend_begin_lf_shutdown(void) {
  portENTER_CRITICAL(&s_lock);
  s_is_lf_shutting_down = true;
  portEXIT_CRITICAL(&s_lock);
}

bool rf_frontend_is_lf_shutting_down(void) {
  portENTER_CRITICAL(&s_lock);
  bool is_shutting_down = s_is_lf_shutting_down;
  portEXIT_CRITICAL(&s_lock);
  return is_shutting_down;
}

esp_err_t rf_frontend_reserve(rf_frontend_mode_t mode) {
  if (mode <= RF_FRONTEND_IDLE || mode >= RF_FRONTEND_COUNT)
    return ESP_ERR_INVALID_ARG;
  void *task = xTaskGetCurrentTaskHandle();
  esp_err_t result = ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_lock);
  if (s_mode == RF_FRONTEND_IDLE && s_reservation_owner == NULL &&
      !(s_is_lf_shutting_down && mode == RF_FRONTEND_LF_125KHZ)) {
    s_reservation_owner = task;
    s_reserved_mode = mode;
    result = ESP_OK;
  }
  portEXIT_CRITICAL(&s_lock);
  return result;
}

esp_err_t rf_frontend_unreserve(rf_frontend_mode_t mode) {
  void *task = xTaskGetCurrentTaskHandle();
  esp_err_t result = ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_lock);
  if (s_reservation_owner == task && s_reserved_mode == mode && s_mode == RF_FRONTEND_IDLE) {
    s_reservation_owner = NULL;
    s_reserved_mode = RF_FRONTEND_IDLE;
    result = ESP_OK;
  }
  portEXIT_CRITICAL(&s_lock);
  return result;
}

bool rf_frontend_can_access(rf_frontend_mode_t mode) {
  if (mode <= RF_FRONTEND_IDLE || mode >= RF_FRONTEND_COUNT)
    return false;
  void *task = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&s_lock);
  bool can_access =
      s_reservation_owner == NULL || (s_reservation_owner == task && s_reserved_mode == mode);
  portEXIT_CRITICAL(&s_lock);
  return can_access;
}

bool rf_frontend_owns_reservation(rf_frontend_mode_t mode) {
  if (mode <= RF_FRONTEND_IDLE || mode >= RF_FRONTEND_COUNT)
    return false;
  void *task = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&s_lock);
  bool is_owner = task != NULL && s_reservation_owner == task && s_reserved_mode == mode;
  portEXIT_CRITICAL(&s_lock);
  return is_owner;
}

rf_frontend_mode_t rf_frontend_get_mode(void) {
  portENTER_CRITICAL(&s_lock);
  rf_frontend_mode_t mode = s_mode;
  portEXIT_CRITICAL(&s_lock);
  return mode;
}

const char *rf_frontend_mode_name(rf_frontend_mode_t mode) {
  switch (mode) {
    case RF_FRONTEND_LF_125KHZ:
      return "LF 125 kHz";
    case RF_FRONTEND_NFC_13MHZ:
      return "NFC 13.56 MHz";
    default:
      return "idle";
  }
}
