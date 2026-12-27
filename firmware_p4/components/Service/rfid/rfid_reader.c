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

#include "rfid_reader.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "lf_rfid.h"

_Static_assert(LF_RFID_SAMPLE_CAPACITY <= RFID_EM4100_MAX_SAMPLES,
               "Reader buffer exceeds decoder bound");

static const char *TAG = "RFID_READER";

esp_err_t rfid_reader_read_em4100(uint32_t timeout_ms, rfid_em4100_record_t *out_record) {
  if (out_record == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  memset(out_record, 0, sizeof(*out_record));
  if (timeout_ms < LF_RFID_SAMPLE_MIN_MS || timeout_ms > LF_RFID_SAMPLE_MAX_MS) {
    return ESP_ERR_INVALID_ARG;
  }
  uint8_t *samples = heap_caps_malloc(LF_RFID_SAMPLE_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (samples == NULL) {
    ESP_LOGE(TAG, "LF receive buffer allocation failed");
    return ESP_ERR_NO_MEM;
  }
  size_t count = 0;
  esp_err_t error = lf_rfid_sample_read(timeout_ms, samples, LF_RFID_SAMPLE_CAPACITY, &count);
  if (error == ESP_OK) {
    if (count > LF_RFID_SAMPLE_CAPACITY) {
      error = ESP_ERR_INVALID_SIZE;
    } else if (!rfid_em4100_decode_samples(samples, count, out_record)) {
      error = ESP_ERR_NOT_FOUND;
    }
  }
  free(samples);
  return error;
}
