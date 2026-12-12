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

#include "host_link_port_archive.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "port_scanner.h"
#include "spi_protocol.h"

#define ARCHIVE_REQUEST_BYTES 34U
#define ARCHIVE_HEADER_BYTES  26U
#define ARCHIVE_NETWORK_BYTES 96U
#define ARCHIVE_HOST_BYTES    24U
#define ARCHIVE_PORT_BYTES    84U
#define ARCHIVE_VERSION       1U

static const char *TAG = "HOST_PORT_ARCHIVE";
static atomic_bool s_owns_page;
static port_scanner_browse_kind_t s_kind;

static uint32_t read_u32(const uint8_t *data);
static uint8_t browse(const uint8_t *payload, uint16_t length);
static uint8_t page(uint8_t *out, uint16_t capacity, uint16_t *out_length);

void host_port_archive_stop(void) {
  if (!atomic_load(&s_owns_page))
    return;
  port_scanner_close_page();
  if (!port_scanner_is_browsing())
    atomic_store(&s_owns_page, false);
}

bool host_port_archive_is_active(void) {
  return atomic_load(&s_owns_page) && port_scanner_is_browsing();
}

uint8_t host_port_archive_handle(uint16_t command,
                                 const uint8_t *payload,
                                 uint16_t length,
                                 uint8_t *out,
                                 uint16_t capacity,
                                 uint16_t *out_length) {
  *out_length = 0;
  switch (command) {
    case SPI_ID_HOST_PORT_ARCHIVE_BROWSE:
      return browse(payload, length);
    case SPI_ID_HOST_PORT_ARCHIVE_PAGE:
      return length == 0 ? page(out, capacity, out_length) : SPI_STATUS_INVALID_ARG;
    case SPI_ID_HOST_PORT_ARCHIVE_CLOSE:
      if (length != 0 || capacity < 1)
        return SPI_STATUS_INVALID_ARG;
      host_port_archive_stop();
      out[0] = host_port_archive_is_active();
      *out_length = 1;
      return SPI_STATUS_OK;
    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}

static uint32_t read_u32(const uint8_t *data) {
  return (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16) |
         ((uint32_t)data[3] << 24);
}

static uint8_t browse(const uint8_t *payload, uint16_t length) {
  if (payload == NULL || length < ARCHIVE_REQUEST_BYTES ||
      length >= ARCHIVE_REQUEST_BYTES + PORT_SCANNER_PATH_LENGTH ||
      payload[0] >= PORT_SCANNER_BROWSE_COUNT || payload[1] > 1 ||
      memchr(payload + 18, 0, PORT_SCANNER_IP_LENGTH) == NULL ||
      memchr(payload + ARCHIVE_REQUEST_BYTES, 0, length - ARCHIVE_REQUEST_BYTES) != NULL)
    return SPI_STATUS_INVALID_ARG;
  if (payload[0] == PORT_SCANNER_BROWSE_NETWORKS ? length != ARCHIVE_REQUEST_BYTES
                                                 : length == ARCHIVE_REQUEST_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (host_port_archive_is_active())
    return SPI_STATUS_BUSY;
  port_scanner_browse_request_t request = {
      .kind = payload[0],
      .is_previous = payload[1],
      .number = read_u32(payload + 2),
      .cursor = read_u32(payload + 6),
      .host = {.first_record = read_u32(payload + 10), .count = read_u32(payload + 14)}};
  memcpy(request.host.ip, payload + 18, sizeof(request.host.ip));
  memcpy(request.path, payload + ARCHIVE_REQUEST_BYTES, length - ARCHIVE_REQUEST_BYTES);
  esp_err_t error = port_scanner_browse(&request);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Archive request failed: %s", esp_err_to_name(error));
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  s_kind = request.kind;
  atomic_store(&s_owns_page, true);
  return SPI_STATUS_OK;
}

static uint8_t page(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (!atomic_load(&s_owns_page))
    return SPI_STATUS_INVALID_ARG;
  if (capacity < ARCHIVE_HEADER_BYTES)
    return SPI_STATUS_INVALID_ARG;
  uint8_t result = SPI_STATUS_ERROR;
  port_scanner_page_t *snapshot =
      heap_caps_calloc(1, sizeof(*snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (snapshot == NULL) {
    ESP_LOGE(TAG, "Cannot allocate archive response snapshot");
    goto cleanup;
  }
  port_scanner_get_page(snapshot);
  if (snapshot->count > PORT_SCANNER_PAGE_SIZE)
    goto cleanup;
  size_t row_bytes = s_kind == PORT_SCANNER_BROWSE_NETWORKS ? ARCHIVE_NETWORK_BYTES
                     : s_kind == PORT_SCANNER_BROWSE_HOSTS  ? ARCHIVE_HOST_BYTES
                                                            : ARCHIVE_PORT_BYTES;
  uint8_t count =
      snapshot->is_busy || snapshot->error != ESP_OK || s_kind == PORT_SCANNER_BROWSE_DELETE
          ? 0
          : snapshot->count;
  size_t total = ARCHIVE_HEADER_BYTES + row_bytes * count;
  if (total > capacity)
    goto cleanup;
  memset(out, 0, total);
  out[0] = ARCHIVE_VERSION;
  out[1] = s_kind;
  out[2] = snapshot->is_busy;
  out[3] = snapshot->is_partial;
  out[4] = snapshot->has_next;
  out[5] = count;
  memcpy(out + 6, &snapshot->error, sizeof(snapshot->error));
  memcpy(out + 10, &snapshot->number, sizeof(snapshot->number));
  memcpy(out + 14, &snapshot->total, sizeof(snapshot->total));
  memcpy(out + 18, &snapshot->cursor, sizeof(snapshot->cursor));
  memcpy(out + 22, &snapshot->next_cursor, sizeof(snapshot->next_cursor));
  for (uint8_t index = 0; index < count; ++index) {
    uint8_t *row = out + ARCHIVE_HEADER_BYTES + index * row_bytes;
    if (s_kind == PORT_SCANNER_BROWSE_NETWORKS) {
      memcpy(row,
             snapshot->files[index],
             strnlen(snapshot->files[index], PORT_SCANNER_NAME_LENGTH - 1));
      memcpy(row + PORT_SCANNER_NAME_LENGTH,
             snapshot->labels[index],
             strnlen(snapshot->labels[index], PORT_SCANNER_TARGET_LENGTH - 1));
    } else if (s_kind == PORT_SCANNER_BROWSE_HOSTS) {
      const port_scanner_host_t *host = &snapshot->hosts[index];
      memcpy(row, host->ip, strnlen(host->ip, sizeof(host->ip) - 1));
      memcpy(row + 16, &host->first_record, sizeof(host->first_record));
      memcpy(row + 20, &host->count, sizeof(host->count));
    } else {
      const port_scan_result_t *entry = &snapshot->results[index];
      uint16_t port = entry->port;
      memcpy(row, entry->ip_str, strnlen(entry->ip_str, sizeof(entry->ip_str) - 1));
      memcpy(row + 16, &port, sizeof(port));
      row[18] = entry->protocol;
      row[19] = entry->status;
      memcpy(row + 20, entry->banner, strnlen(entry->banner, sizeof(entry->banner) - 1));
    }
  }
  *out_length = total;
  result = SPI_STATUS_OK;
cleanup:
  free(snapshot);
  return result;
}
