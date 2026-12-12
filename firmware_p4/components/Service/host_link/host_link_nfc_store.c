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

#include "host_link_nfc_store.h"

#include <string.h>

#include "esp_log.h"

#include "nfc_store.h"
#include "led_control.h"
#include "spi_protocol.h"

#define STORE_HEADER_BYTES 2U
#define STORE_RECORD_BYTES 50U
#define STORE_VERSION      1U
#define BYTE_SHIFT         8U

static const char *TAG = "HOST_NFC_STORE";

uint8_t host_nfc_store_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL)
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command != SPI_ID_NFC_STORE_LIST)
    return SPI_STATUS_UNSUPPORTED;
  if (request->length != 0)
    return SPI_STATUS_INVALID_ARG;
  int count = 0;
  esp_err_t error = nfc_store_count_checked(&count);
  if (error != ESP_OK || count < 0 || count > NFC_STORE_MAX_ENTRIES) {
    ESP_LOGW(TAG, "Cannot read NFC library count: %s", esp_err_to_name(error));
    led_signal_warning();
    return SPI_STATUS_ERROR;
  }
  size_t length = STORE_HEADER_BYTES + (size_t)count * STORE_RECORD_BYTES;
  if (request->capacity < length)
    return SPI_STATUS_INVALID_ARG;
  memset(request->out, 0, length);
  request->out[0] = STORE_VERSION;
  request->out[1] = (uint8_t)count;
  for (int index = 0; index < count; ++index) {
    nfc_store_info_t info = {0};
    error = nfc_store_get_info(index, &info);
    if (error != ESP_OK || info.uid_len == 0 || info.uid_len > sizeof(info.uid) ||
        info.payload_len > NFC_STORE_PAYLOAD_MAX || (unsigned)info.protocol > UINT8_MAX ||
        memchr(info.name, 0, sizeof(info.name)) == NULL) {
      ESP_LOGW(TAG, "Cannot read NFC library entry %d", index);
      led_signal_warning();
      return SPI_STATUS_ERROR;
    }
    uint8_t *out = request->out + STORE_HEADER_BYTES + (size_t)index * STORE_RECORD_BYTES;
    *out++ = (uint8_t)index;
    memcpy(out, info.name, sizeof(info.name));
    out += sizeof(info.name);
    *out++ = (uint8_t)info.protocol;
    *out++ = info.uid_len;
    memcpy(out, info.uid, info.uid_len);
    out += sizeof(info.uid);
    memcpy(out, info.atqa, sizeof(info.atqa));
    out += sizeof(info.atqa);
    *out++ = info.sak;
    *out++ = (uint8_t)info.payload_len;
    *out = (uint8_t)(info.payload_len >> BYTE_SHIFT);
  }
  request->out_length = (uint16_t)length;
  return SPI_STATUS_OK;
}
