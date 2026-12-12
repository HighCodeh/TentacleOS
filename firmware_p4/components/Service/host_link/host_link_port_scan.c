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

#include "host_link_port_scan.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

#include "host_link_web.h"
#include "port_scanner.h"
#include "spi_protocol.h"

#define SCAN_REQUEST_HEADER  6U
#define SCAN_STATUS_BYTES    171U
#define SCAN_STATUS_VERSION  1U
#define SCAN_ROWS_MAX        4U
#define SCAN_ROW_BYTES       84U
#define SCAN_ROWS_HEADER     5U
#define SCAN_FLAG_BUSY       1U
#define SCAN_FLAG_PROBING    2U
#define SCAN_FLAG_PING       4U
#define SCAN_FLAG_DISCOVERED 8U
#define SCAN_FLAG_OWNED      16U

static const char *TAG = "HOST_PORT_SCAN";
static atomic_bool s_owns_scan;

static uint8_t start(const uint8_t *payload, uint16_t length);
static uint8_t status(uint8_t *out, uint16_t capacity, uint16_t *out_length);
static uint8_t results(
    const uint8_t *payload, uint16_t length, uint8_t *out, uint16_t capacity, uint16_t *out_length);

void host_port_scan_stop(void) {
  if (host_port_scan_is_active())
    port_scanner_stop();
}

bool host_port_scan_is_active(void) {
  if (!atomic_load(&s_owns_scan))
    return false;
  port_scanner_snapshot_t snapshot;
  port_scanner_get_snapshot(&snapshot);
  if (!snapshot.is_busy) {
    atomic_store(&s_owns_scan, false);
    return false;
  }
  return true;
}

uint8_t host_port_scan_handle(uint16_t command,
                              const uint8_t *payload,
                              uint16_t length,
                              uint8_t *out,
                              uint16_t capacity,
                              uint16_t *out_length) {
  *out_length = 0;
  switch (command) {
    case SPI_ID_HOST_PORT_SCAN_START:
      return start(payload, length);
    case SPI_ID_HOST_PORT_SCAN_STOP:
      if (length != 0)
        return SPI_STATUS_INVALID_ARG;
      host_port_scan_stop();
      return SPI_STATUS_OK;
    case SPI_ID_HOST_PORT_SCAN_STATUS:
      if (length != 0)
        return SPI_STATUS_INVALID_ARG;
      return status(out, capacity, out_length);
    case SPI_ID_HOST_PORT_SCAN_RESULTS:
      return results(payload, length, out, capacity, out_length);
    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}

static uint8_t start(const uint8_t *payload, uint16_t length) {
  if (payload == NULL || length < SCAN_REQUEST_HEADER || payload[0] >= PORT_SCANNER_TARGET_COUNT ||
      payload[1] >= PORT_SCANNER_PORTS_COUNT || payload[2] >= PORT_SCANNER_PROTOCOL_COUNT ||
      payload[3] > 1 || payload[4] >= PORT_SCANNER_TARGET_LENGTH ||
      payload[5] >= PORT_SCANNER_PORTS_LENGTH ||
      length != SCAN_REQUEST_HEADER + payload[4] + payload[5] ||
      memchr(payload + SCAN_REQUEST_HEADER, 0, length - SCAN_REQUEST_HEADER) != NULL)
    return SPI_STATUS_INVALID_ARG;
  if (host_port_scan_is_active())
    return SPI_STATUS_BUSY;
  port_scanner_config_t config = {.target_mode = payload[0],
                                  .port_mode = payload[1],
                                  .protocol_mode = payload[2],
                                  .is_ping_enabled = payload[3]};
  memcpy(config.target, payload + SCAN_REQUEST_HEADER, payload[4]);
  memcpy(config.ports, payload + SCAN_REQUEST_HEADER + payload[4], payload[5]);
  res_handle_t lease = host_link_web_get_wifi_lease();
  esp_err_t error = lease != RES_HANDLE_NONE ? port_scanner_start_with_lease(&config, lease)
                                             : port_scanner_start(&config);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Cannot start scan: %s", esp_err_to_name(error));
    return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY
           : error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG
                                          : SPI_STATUS_ERROR;
  }
  atomic_store(&s_owns_scan, true);
  ESP_LOGI(TAG, "Network scan started");
  return SPI_STATUS_OK;
}

static uint8_t status(uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  if (capacity < SCAN_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  bool is_owned = host_port_scan_is_active();
  port_scanner_snapshot_t snapshot;
  port_scanner_get_snapshot(&snapshot);
  memset(out, 0, SCAN_STATUS_BYTES);
  out[0] = SCAN_STATUS_VERSION;
  out[1] = snapshot.state;
  out[2] = (snapshot.is_busy ? SCAN_FLAG_BUSY : 0) | (snapshot.is_probing ? SCAN_FLAG_PROBING : 0) |
           (snapshot.is_ping_enabled ? SCAN_FLAG_PING : 0) |
           (snapshot.is_discovery_complete ? SCAN_FLAG_DISCOVERED : 0) |
           (is_owned ? SCAN_FLAG_OWNED : 0);
  out[3] = snapshot.active_protocol;
  out[4] = snapshot.probe_count;
  memcpy(out + 5, &snapshot.stored, sizeof(snapshot.stored));
  memcpy(out + 7, &snapshot.error, sizeof(snapshot.error));
  memcpy(out + 11, &snapshot.storage_error, sizeof(snapshot.storage_error));
  const uint32_t counts[] = {snapshot.hosts_probed,
                             snapshot.hosts_done,
                             snapshot.hosts_total,
                             snapshot.hosts_skipped,
                             snapshot.hosts_responded,
                             snapshot.ports_done,
                             snapshot.ports_total,
                             snapshot.found,
                             snapshot.uncertain,
                             snapshot.filtered,
                             snapshot.saved};
  memcpy(out + 15, counts, sizeof(counts));
  memcpy(
      out + 59, snapshot.current_ip, strnlen(snapshot.current_ip, sizeof(snapshot.current_ip) - 1));
  memcpy(out + 75,
         snapshot.archive_path,
         strnlen(snapshot.archive_path, sizeof(snapshot.archive_path) - 1));
  *out_length = SCAN_STATUS_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t results(const uint8_t *payload,
                       uint16_t length,
                       uint8_t *out,
                       uint16_t capacity,
                       uint16_t *out_length) {
  if (payload == NULL || length != 2 || capacity < SCAN_ROWS_HEADER)
    return SPI_STATUS_INVALID_ARG;
  uint16_t offset = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
  if (offset > PORT_SCANNER_RESULTS_MAX)
    return SPI_STATUS_INVALID_ARG;
  port_scanner_snapshot_t snapshot;
  port_scanner_get_snapshot(&snapshot);
  memcpy(out, &snapshot.stored, sizeof(snapshot.stored));
  memcpy(out + 2, &offset, sizeof(offset));
  out[4] = 0;
  size_t used = SCAN_ROWS_HEADER;
  for (uint16_t index = offset; index < snapshot.stored && out[4] < SCAN_ROWS_MAX; ++index) {
    if (capacity - used < SCAN_ROW_BYTES)
      break;
    port_scan_result_t result;
    if (!port_scanner_get_result(index, &result))
      break;
    uint8_t *row = out + used;
    memset(row, 0, SCAN_ROW_BYTES);
    uint16_t port = result.port;
    memcpy(row, result.ip_str, strnlen(result.ip_str, sizeof(result.ip_str) - 1));
    memcpy(row + 16, &port, sizeof(port));
    row[18] = result.protocol;
    row[19] = result.status;
    memcpy(row + 20, result.banner, strnlen(result.banner, sizeof(result.banner) - 1));
    used += SCAN_ROW_BYTES;
    ++out[4];
  }
  *out_length = used;
  return SPI_STATUS_OK;
}
