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

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "nfc_profile_catalog.h"
#include "spi_protocol.h"

static bool s_idle = true, s_running, s_fail_alloc;
static uint32_t s_ticket;
static unsigned s_starts, s_warnings;
static esp_err_t s_error;

bool host_link_operations_are_idle(void) { return s_idle; }
bool nfc_profile_catalog_is_active(void) { return s_running; }
void *heap_caps_calloc(size_t n, size_t size, unsigned caps) {
  assert(caps == 3);
  return s_fail_alloc ? NULL : calloc(n, size);
}
void led_signal_warning(void) { s_warnings++; }
void led_signal_error(void) {}
esp_err_t nfc_profile_catalog_start(const void *owner, const nfc_profile_query_t *query,
                                  uint32_t *ticket) {
  assert(owner != NULL && query->identity.uid_len == 4 && query->identity.uid[0] == 0x42);
  assert(query->identity.protocol == HB_PROTO_MF_CLASSIC && query->cursor == 16);
  *ticket = ++s_ticket;
  s_starts++;
  s_running = true;
  return ESP_OK;
}
esp_err_t nfc_profile_catalog_release(const void *owner) {
  assert(owner != NULL);
  return s_running ? ESP_ERR_INVALID_STATE : ESP_OK;
}
esp_err_t nfc_profile_catalog_get(const void *owner, uint32_t ticket,
                                nfc_profile_catalog_status_t *status, nfc_profile_page_t *page) {
  assert(owner != NULL && ticket == s_ticket);
  status->is_running = s_running;
  status->error = s_error;
  if (!s_running && s_error == ESP_OK) {
    page->count = 4;
    page->has_more = true;
    page->next_cursor = 32;
    page->rejected_files = 2;
    for (unsigned i = 0; i < 4; i++) {
      memset(page->entries[i].name, 'a' + i, 127);
      page->entries[i].name[127] = 0;
    }
  }
  return ESP_OK;
}
int main(void) {
  uint8_t out[531], payload[16] = {6,4,0x42};
  uint32_t cursor = 16;
  memcpy(payload + 12, &cursor, 4);
  host_rf_request_t request = {.command=SPI_ID_NFC_CATALOG_START,.payload=payload,
                              .length=16,.out=out,.capacity=sizeof(out)};
  s_idle = false;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_BUSY && s_starts == 0);
  s_idle = true;
  payload[1] = 11;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_INVALID_ARG);
  payload[1] = 4;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK && request.out_length == 4);
  memcpy(payload, out, 4);
  request.command = SPI_ID_NFC_CATALOG_STATUS;
  request.length = 4;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK && request.out_length == 18);
  assert(out[1] == 1 && out[14] == 0);
  request.command = SPI_ID_NFC_CATALOG_STOP;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK && out[0] == 1);
  s_running = false;
  request.command = SPI_ID_NFC_CATALOG_STATUS;
  out[530] = 0xA5;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK && request.out_length == 530);
  assert(out[530] == 0xA5 && out[14] == 4 && out[15] == 1 && out[16] == 2);
  assert(out[18] == 127 && out[146] == 127);
  request.capacity = 529;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_INVALID_ARG);
  request.capacity = sizeof(out);
  payload[0]++;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_INVALID_ARG);
  payload[0]--;
  s_error = ESP_ERR_NO_MEM;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK && request.out_length == 18);
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK && s_warnings == 1);
  s_fail_alloc = true;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_ERROR);
  s_fail_alloc = false;
  request.command = SPI_ID_NFC_CATALOG_STOP;
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK);
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_OK);
  host_nfc_catalog_disconnect();
  assert(host_nfc_catalog_handle(&request) == SPI_STATUS_INVALID_ARG);
  return 0;
}
