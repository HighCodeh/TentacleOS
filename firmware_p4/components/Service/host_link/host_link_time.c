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

#include "host_link_time.h"

#include <string.h>

#include "esp_log.h"

#include "spi_protocol.h"
#include "time_sync.h"

#define STATUS_SIZE               68U
#define WIRE_PREFS_SIZE           4U
#define VERSION                   1U
#define CATALOG_HEADER_SIZE       5U
#define CATALOG_PAGE_SIZE         8U
#define CATALOG_ENTRY_HEADER_SIZE 3U
#define BYTE_BITS                 8U
#define FLAG_READY                1U
#define FLAG_BUSY                 2U
#define FLAG_AUTO                 4U
#define FLAG_CONNECTED            8U
#define FLAG_NTP                  16U
#define FLAG_SYNCED               32U

static const char *TAG = "HOST_TIME";
static uint8_t catalog(
    const uint8_t *payload, uint16_t length, uint8_t *out, uint16_t capacity, uint16_t *out_length);
static void write_u32(uint8_t *out, uint32_t value);

uint8_t host_time_handle(uint16_t command,
                         const uint8_t *payload,
                         uint16_t length,
                         uint8_t *out,
                         uint16_t capacity,
                         uint16_t *out_length) {
  if (out == NULL || out_length == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_TIME_CATALOG)
    return catalog(payload, length, out, capacity, out_length);
  if (capacity < STATUS_SIZE)
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket = 0;
  esp_err_t result = ESP_OK;
  if (command == SPI_ID_TIME_SAVE) {
    if (length != WIRE_PREFS_SIZE || payload[0] != VERSION || payload[1] > 1)
      return SPI_STATUS_INVALID_ARG;
    time_sync_preferences_t preferences = {
        .is_automatic = payload[1] != 0, .region = payload[2], .zone = payload[3]};
    result = time_sync_save(&preferences, &ticket);
  } else if (command == SPI_ID_TIME_SYNC && length == 0) {
    result = time_sync_request(&ticket);
  } else if (command == SPI_ID_TIME_RELOAD && length == 0) {
    result = time_sync_reload(&ticket);
  } else if (command == SPI_ID_TIME_STATUS && length == 0) {
    result = time_sync_start();
  } else {
    return SPI_STATUS_UNSUPPORTED;
  }
  if (result != ESP_OK) {
    ESP_LOGW(TAG, "Clock request rejected: %s", esp_err_to_name(result));
    return result == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
  }
  time_sync_snapshot_t state;
  time_sync_snapshot(&state);
  memset(out, 0, STATUS_SIZE);
  out[0] = VERSION;
  out[1] = (state.is_ready ? FLAG_READY : 0) | (state.is_busy ? FLAG_BUSY : 0) |
           (state.preferences.is_automatic ? FLAG_AUTO : 0) |
           (state.is_connected ? FLAG_CONNECTED : 0) | (state.is_ntp_active ? FLAG_NTP : 0) |
           (state.is_synchronized ? FLAG_SYNCED : 0);
  out[2] = state.preferences.region;
  out[3] = state.preferences.zone;
  write_u32(out + 4, state.ticket);
  write_u32(out + 8, state.completed_ticket);
  write_u32(out + 12, (uint32_t)state.error);
  write_u32(out + 16, (uint32_t)state.network_error);
  write_u32(out + 20, state.sample_age);
  write_u32(out + 24, state.stack_minimum);
  memcpy(out + 28, state.local_time, sizeof(state.local_time));
  *out_length = STATUS_SIZE;
  return SPI_STATUS_OK;
}

static uint8_t catalog(const uint8_t *payload,
                       uint16_t length,
                       uint8_t *out,
                       uint16_t capacity,
                       uint16_t *out_length) {
  if (length != 2 || payload[0] > 1 || capacity < CATALOG_HEADER_SIZE)
    return SPI_STATUS_INVALID_ARG;
  uint8_t count = payload[0] == 0 ? TIME_REGION_COUNT : TIME_ZONE_COUNT;
  uint8_t offset = payload[1];
  if (offset >= count)
    return SPI_STATUS_INVALID_ARG;
  uint16_t used = CATALOG_HEADER_SIZE;
  out[0] = VERSION;
  out[1] = payload[0];
  out[2] = count;
  out[3] = offset;
  out[4] = 0;
  for (uint8_t index = offset; index < count && out[4] < CATALOG_PAGE_SIZE; ++index) {
    const char *name = payload[0] == 0 ? TIME_REGIONS[index].name : TIME_ZONES[index].name;
    size_t size = strlen(name);
    if (size > TIME_ZONE_NAME_MAX || used + CATALOG_ENTRY_HEADER_SIZE + size > capacity)
      return SPI_STATUS_ERROR;
    out[used++] = index;
    out[used++] = payload[0] == 0 ? index : TIME_ZONES[index].region;
    out[used++] = (uint8_t)size;
    memcpy(out + used, name, size);
    used += size;
    ++out[4];
  }
  *out_length = used;
  return SPI_STATUS_OK;
}

static void write_u32(uint8_t *out, uint32_t value) {
  for (size_t index = 0; index < sizeof(value); ++index)
    out[index] = (uint8_t)(value >> (BYTE_BITS * index));
}
