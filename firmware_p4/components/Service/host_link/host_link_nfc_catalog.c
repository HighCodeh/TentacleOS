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

#include "host_link_nfc_catalog.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "host_link.h"
#include "led_control.h"
#include "nfc_profile_catalog.h"
#include "spi_protocol.h"

#define QUERY_BYTES             16U
#define QUERY_UID_LENGTH_OFFSET 1U
#define QUERY_UID_OFFSET        2U
#define QUERY_CURSOR_OFFSET     12U
#define TICKET_BYTES            4U
#define STATUS_HEADER_BYTES     18U
#define STATUS_RUNNING_OFFSET   1U
#define STATUS_TICKET_OFFSET    2U
#define STATUS_ERROR_OFFSET     6U
#define STATUS_CURSOR_OFFSET    10U
#define STATUS_COUNT_OFFSET     14U
#define STATUS_MORE_OFFSET      15U
#define STATUS_REJECTED_OFFSET  16U
#define STATUS_MAX_BYTES (STATUS_HEADER_BYTES + NFC_PROFILE_PAGE_ENTRIES * NFC_PROFILE_NAME_BYTES)

static const char *TAG = "HOST_NFC_CATALOG";
static const char OWNER;
static uint32_t s_ticket;
static bool s_valid;
static bool s_reported_error;

bool host_nfc_catalog_is_active(void) {
  return nfc_profile_catalog_is_active();
}

void host_nfc_catalog_disconnect(void) {
  (void)nfc_profile_catalog_release(&OWNER);
  s_valid = false;
}

uint8_t host_nfc_catalog_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || request->payload == NULL)
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_CATALOG_START) {
    if (request->length != QUERY_BYTES || request->capacity < TICKET_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (!host_link_operations_are_idle())
      return SPI_STATUS_BUSY;
    nfc_profile_query_t query = {0};
    query.identity.protocol = request->payload[0];
    query.identity.uid_len = request->payload[QUERY_UID_LENGTH_OFFSET];
    memcpy(query.identity.uid, request->payload + QUERY_UID_OFFSET, sizeof(query.identity.uid));
    memcpy(&query.cursor, request->payload + QUERY_CURSOR_OFFSET, sizeof(query.cursor));
    if (query.identity.uid_len == 0 || query.identity.uid_len > sizeof(query.identity.uid) ||
        (query.identity.protocol != HB_PROTO_MF_CLASSIC &&
         query.identity.protocol != HB_PROTO_MF_PLUS &&
         query.identity.protocol != HB_PROTO_MF_ULTRALIGHT &&
         query.identity.protocol != HB_PROTO_ISO15693 && query.identity.protocol != HB_PROTO_SLIX))
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    esp_err_t error = nfc_profile_catalog_start(&OWNER, &query, &ticket);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Cannot start catalog: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    s_ticket = ticket;
    s_valid = true;
    s_reported_error = false;
    memcpy(request->out, &ticket, sizeof(ticket));
    request->out_length = sizeof(ticket);
    return SPI_STATUS_OK;
  }
  if (request->length != TICKET_BYTES || !s_valid)
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket;
  memcpy(&ticket, request->payload, sizeof(ticket));
  if (ticket != s_ticket)
    return SPI_STATUS_INVALID_ARG;
  if (request->command == SPI_ID_NFC_CATALOG_STOP) {
    if (request->capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    request->out[0] = nfc_profile_catalog_release(&OWNER) == ESP_OK ? 0 : 1;
    request->out_length = 1;
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_NFC_CATALOG_STATUS || request->capacity < STATUS_MAX_BYTES)
    return SPI_STATUS_INVALID_ARG;
  nfc_profile_page_t *page =
      heap_caps_calloc(1, sizeof(*page), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (page == NULL) {
    ESP_LOGE(TAG, "Cannot allocate catalog response");
    led_signal_error();
    return SPI_STATUS_ERROR;
  }
  nfc_profile_catalog_status_t status;
  esp_err_t error = nfc_profile_catalog_get(&OWNER, ticket, &status, page);
  if (error != ESP_OK) {
    free(page);
    return SPI_STATUS_BUSY;
  }
  uint8_t *out = request->out;
  memset(out, 0, STATUS_HEADER_BYTES);
  out[0] = 1;
  out[STATUS_RUNNING_OFFSET] = status.is_running;
  memcpy(out + STATUS_TICKET_OFFSET, &ticket, sizeof(ticket));
  int32_t result = status.error;
  memcpy(out + STATUS_ERROR_OFFSET, &result, sizeof(result));
  memcpy(out + STATUS_CURSOR_OFFSET, &page->next_cursor, sizeof(page->next_cursor));
  out[STATUS_COUNT_OFFSET] = page->count;
  out[STATUS_MORE_OFFSET] = page->has_more;
  memcpy(out + STATUS_REJECTED_OFFSET, &page->rejected_files, sizeof(page->rejected_files));
  size_t offset = STATUS_HEADER_BYTES;
  for (uint8_t i = 0; i < page->count; i++) {
    size_t length = strlen(page->entries[i].name);
    out[offset++] = length;
    memcpy(out + offset, page->entries[i].name, length);
    offset += length;
  }
  request->out_length = offset;
  free(page);
  if (status.error != ESP_OK && !s_reported_error) {
    s_reported_error = true;
    ESP_LOGW(TAG, "Catalog failed: %s", esp_err_to_name(status.error));
    led_signal_warning();
  }
  return SPI_STATUS_OK;
}
