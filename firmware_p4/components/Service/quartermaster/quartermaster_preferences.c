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

#include "quartermaster_preferences.h"

#include <string.h>
#include <stdatomic.h>
#include "esp_log.h"
#include "nvs.h"
#include "led_control.h"

#define QM_KEY_NAMESPACE "qm_keys"
static const char *TAG = "QUARTERMASTER_KEYS";
static const char *const KEY_NAMES[QM_CREDENTIAL_COUNT] = {
    "wigle_name", "wigle_token", "wdgwars", "wardrift"};

esp_err_t quartermaster_preferences_read(qm_credential_t field, char *out, size_t capacity) {
  if ((unsigned)field >= QM_CREDENTIAL_COUNT || !out || capacity < QM_KEY_MAX_BYTES + 1U)
    return ESP_ERR_INVALID_ARG;
  memset(out, 0, capacity);
  nvs_handle_t handle;
  esp_err_t error = nvs_open(QM_KEY_NAMESPACE, NVS_READONLY, &handle);
  if (error != ESP_OK)
    return error;
  size_t length = capacity;
  error = nvs_get_str(handle, KEY_NAMES[field], out, &length);
  nvs_close(handle);
  if (error == ESP_OK &&
      (length < 2 || length > capacity || !qm_credentials_valid(field, out, length - 1)))
    error = ESP_FAIL;
  if (error != ESP_OK)
    qm_credentials_wipe(out, capacity);
  return error;
}

esp_err_t quartermaster_preferences_status(qm_credentials_status_t *out_status) {
  if (out_status == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_status, 0, sizeof(*out_status));
  nvs_handle_t handle;
  esp_err_t error = nvs_open(QM_KEY_NAMESPACE, NVS_READONLY, &handle);
  if (error == ESP_ERR_NVS_NOT_FOUND) {
    out_status->available = true;
    return ESP_OK;
  }
  if (error != ESP_OK)
    return error;
  for (unsigned i = 0; i < QM_CREDENTIAL_COUNT; i++) {
    size_t length = 0;
    error = nvs_get_str(handle, KEY_NAMES[i], NULL, &length);
    if (error == ESP_ERR_NVS_NOT_FOUND)
      continue;
    if (error != ESP_OK || length < 2 || length > QM_KEY_MAX_BYTES + 1U) {
      nvs_close(handle);
      out_status->present = 0;
      return error == ESP_OK ? ESP_FAIL : error;
    }
    out_status->present |= (uint8_t)(1U << i);
  }
  nvs_close(handle);
  out_status->available = true;
  return ESP_OK;
}

esp_err_t quartermaster_preferences_set(qm_credential_t field, const char *value, size_t length) {
  if (!qm_credentials_valid(field, value, length))
    return ESP_ERR_INVALID_ARG;
  char copy[QM_KEY_MAX_BYTES + 1U];
  memcpy(copy, value, length);
  copy[length] = 0;
  nvs_handle_t handle;
  esp_err_t error = nvs_open(QM_KEY_NAMESPACE, NVS_READWRITE, &handle);
  if (error == ESP_OK) {
    error = length ? nvs_set_str(handle, KEY_NAMES[field], copy)
                   : nvs_erase_key(handle, KEY_NAMES[field]);
    if (error == ESP_ERR_NVS_NOT_FOUND && !length)
      error = ESP_OK;
    if (error == ESP_OK)
      error = nvs_commit(handle);
    nvs_close(handle);
  }
  qm_credentials_wipe(copy, sizeof(copy));
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Upload credential %s", length ? "saved" : "removed");
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Cannot save upload credential: %s", esp_err_to_name(error));
    led_signal_error();
  }
  return error;
}

static atomic_uint s_theme = QM_THEME_COUNT;
unsigned quartermaster_preferences_theme(void) {
  unsigned theme = atomic_load(&s_theme);
  if (theme < QM_THEME_COUNT)
    return theme;
  nvs_handle_t handle;
  theme = QM_THEME_SYSTEM;
  if (nvs_open("qm_prefs", NVS_READONLY, &handle) == ESP_OK) {
    char value[2] = {0};
    size_t length = sizeof(value);
    if (nvs_get_str(handle, "theme", value, &length) == ESP_OK && length == 2 && value[0] >= '0' &&
        value[0] < '0' + QM_THEME_COUNT && value[1] == 0)
      theme = (unsigned)(value[0] - '0');
    nvs_close(handle);
  }
  unsigned expected = QM_THEME_COUNT;
  atomic_compare_exchange_strong(&s_theme, &expected, theme);
  return atomic_load(&s_theme);
}
esp_err_t quartermaster_preferences_set_theme(unsigned theme) {
  if (theme >= QM_THEME_COUNT)
    return ESP_ERR_INVALID_ARG;
  nvs_handle_t handle;
  esp_err_t error = nvs_open("qm_prefs", NVS_READWRITE, &handle);
  if (error == ESP_OK) {
    const char value[] = {(char)('0' + theme), 0};
    error = nvs_set_str(handle, "theme", value);
    if (error == ESP_OK)
      error = nvs_commit(handle);
    nvs_close(handle);
  }
  if (error == ESP_OK) {
    atomic_store(&s_theme, theme);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Cannot save theme: %s", esp_err_to_name(error));
    led_signal_error();
  }
  return error;
}
