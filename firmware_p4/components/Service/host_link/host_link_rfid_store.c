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

#include "host_link_rfid_store.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"

#include "rfid_store.h"
#include "spi_protocol.h"
#include "led_control.h"

#define STORE_FIELDS_SIZE \
  (RFID_STORE_NAME_SIZE + RFID_STORE_PROTOCOL_SIZE + RFID_STORE_UID_SIZE + RFID_STORE_BITS_SIZE)
#define STORE_RECORD_SIZE (sizeof(uint32_t) + STORE_FIELDS_SIZE)
#define BYTE_SHIFT        8U

static const char *TAG = "HOST_RFID_STORE";
EXT_RAM_BSS_ATTR static rfid_store_card_t s_snapshot[RFID_STORE_CAPACITY];

static void encode_id(uint8_t *out, uint32_t id) {
  for (size_t i = 0; i < sizeof(id); ++i)
    out[i] = (uint8_t)(id >> (i * BYTE_SHIFT));
}

uint8_t host_rfid_store_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length && request->payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_RFID_STORE_LIST) {
    if (request->length != 0)
      return SPI_STATUS_INVALID_ARG;
    uint32_t count;
    if (rfid_store_snapshot(s_snapshot, RFID_STORE_CAPACITY, &count) != ESP_OK)
      return SPI_STATUS_ERROR;
    size_t length = 1 + count * STORE_RECORD_SIZE;
    if (request->capacity < length)
      return SPI_STATUS_INVALID_ARG;
    request->out[0] = (uint8_t)count;
    size_t offset = 1;
    for (uint32_t i = 0; i < count; ++i) {
      rfid_store_card_t *card = &s_snapshot[i];
      encode_id(request->out + offset, card->id);
      offset += sizeof(card->id);
      memcpy(request->out + offset, card->name, sizeof(card->name));
      offset += sizeof(card->name);
      memcpy(request->out + offset, card->proto, sizeof(card->proto));
      offset += sizeof(card->proto);
      memcpy(request->out + offset, card->uid, sizeof(card->uid));
      offset += sizeof(card->uid);
      memcpy(request->out + offset, card->bits, sizeof(card->bits));
      offset += sizeof(card->bits);
    }
    request->out_length = (uint16_t)length;
    return SPI_STATUS_OK;
  }
  esp_err_t error;
  if (request->command == SPI_ID_RFID_STORE_ADD) {
    if (request->length != STORE_FIELDS_SIZE || request->capacity < sizeof(uint32_t))
      return SPI_STATUS_INVALID_ARG;
    rfid_store_card_t card = {0};
    size_t offset = 0;
    memcpy(card.name, request->payload + offset, sizeof(card.name));
    offset += sizeof(card.name);
    memcpy(card.proto, request->payload + offset, sizeof(card.proto));
    offset += sizeof(card.proto);
    memcpy(card.uid, request->payload + offset, sizeof(card.uid));
    offset += sizeof(card.uid);
    memcpy(card.bits, request->payload + offset, sizeof(card.bits));
    uint32_t id;
    error = rfid_store_add(&card, &id);
    if (error == ESP_OK) {
      encode_id(request->out, id);
      request->out_length = sizeof(id);
    }
  } else if (request->command == SPI_ID_RFID_STORE_DELETE) {
    if (request->length != sizeof(uint32_t))
      return SPI_STATUS_INVALID_ARG;
    uint32_t id = 0;
    for (size_t i = 0; i < sizeof(id); ++i)
      id |= (uint32_t)request->payload[i] << (i * BYTE_SHIFT);
    error = rfid_store_delete(id);
  } else {
    return SPI_STATUS_UNSUPPORTED;
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Session library mutation failed: %s", esp_err_to_name(error));
    led_signal_warning();
    return error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG : SPI_STATUS_ERROR;
  }
  ESP_LOGI(TAG, "Session library updated");
  led_signal_info();
  return SPI_STATUS_OK;
}
