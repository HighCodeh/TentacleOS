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

#include "header_pin_lease.h"
#include <stdatomic.h>
#include <stddef.h>
#include "esp_log.h"
#define HEADER_PIN_RESERVED UINT32_MAX
static const char *TAG = "HEADER_PIN";
static atomic_uint s_owner;
static uint32_t s_sequence;
esp_err_t header_pin_lease_acquire(uint32_t *out_token) {
  if (out_token == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_token = 0;
  unsigned expected = 0;
  if (!atomic_compare_exchange_strong(&s_owner, &expected, HEADER_PIN_RESERVED))
    return ESP_ERR_INVALID_STATE;
  if (s_sequence == HEADER_PIN_RESERVED - 1) {
    atomic_store(&s_owner, 0);
    ESP_LOGE(TAG, "Header lease tokens exhausted");
    return ESP_ERR_INVALID_STATE;
  }
  *out_token = ++s_sequence;
  atomic_store(&s_owner, *out_token);
  return ESP_OK;
}
esp_err_t header_pin_lease_release(uint32_t token) {
  if (token == 0 || token == HEADER_PIN_RESERVED)
    return ESP_ERR_INVALID_ARG;
  unsigned expected = token;
  return atomic_compare_exchange_strong(&s_owner, &expected, 0) ? ESP_OK : ESP_ERR_INVALID_STATE;
}
