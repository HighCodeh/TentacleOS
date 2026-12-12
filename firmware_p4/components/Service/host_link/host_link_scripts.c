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

#include "host_link_scripts.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"

#include "script_runner.h"
#include "spi_protocol.h"
#include "tos_api.h"

#define SCRIPT_STATUS_HEADER   16U
#define SCRIPT_STATUS_TEXT_MAX 2800U
#define SCRIPT_AUTH_LENGTH     5U
#define BITS_PER_BYTE          8U

static const char *TAG = "HOST_SCRIPTS";
EXT_RAM_BSS_ATTR static script_runner_snapshot_t s_snapshot;
static uint32_t s_generation;

static void write_u32(uint8_t *out, uint32_t value) {
  for (size_t i = 0; i < sizeof(value); ++i)
    out[i] = (uint8_t)(value >> (i * BITS_PER_BYTE));
}

bool host_scripts_is_active(void) {
  return script_runner_generation_is_running(__atomic_load_n(&s_generation, __ATOMIC_ACQUIRE));
}

void host_scripts_stop(void) {
  script_runner_stop_generation(__atomic_load_n(&s_generation, __ATOMIC_ACQUIRE));
}

uint8_t host_scripts_handle(uint16_t command,
                            const uint8_t *payload,
                            uint16_t length,
                            uint8_t *out,
                            uint16_t capacity,
                            uint16_t *out_length) {
  if (out_length == NULL || out == NULL || (length != 0 && payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (command == SPI_ID_HOST_SCRIPT_START) {
    if (length == 0 || length >= SCRIPT_RUNNER_NAME_MAX || memchr(payload, 0, length))
      return SPI_STATUS_INVALID_ARG;
    char name[SCRIPT_RUNNER_NAME_MAX];
    memcpy(name, payload, length);
    name[length] = '\0';
    esp_err_t error = script_runner_start_remote(name);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Script start rejected: %s", esp_err_to_name(error));
      return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    script_runner_snapshot(&s_snapshot);
    __atomic_store_n(&s_generation, s_snapshot.generation, __ATOMIC_RELEASE);
    ESP_LOGI(TAG, "Remote script started: %s", name);
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_SCRIPT_STOP) {
    if (length != 0)
      return SPI_STATUS_INVALID_ARG;
    host_scripts_stop();
    return SPI_STATUS_OK;
  }
  script_runner_snapshot(&s_snapshot);
  if (command == SPI_ID_HOST_SCRIPT_AUTHORIZE) {
    if (length != SCRIPT_AUTH_LENGTH || payload[4] > 1)
      return SPI_STATUS_INVALID_ARG;
    uint32_t generation = 0;
    for (size_t i = 0; i < sizeof(generation); ++i)
      generation |= (uint32_t)payload[i] << (i * BITS_PER_BYTE);
    if (generation != __atomic_load_n(&s_generation, __ATOMIC_ACQUIRE) ||
        generation != s_snapshot.generation)
      return SPI_STATUS_BUSY;
    return script_runner_authorize(generation, payload[4] != 0) == ESP_OK ? SPI_STATUS_OK
                                                                          : SPI_STATUS_BUSY;
  }
  if (command != SPI_ID_HOST_SCRIPT_STATUS || length != 0)
    return SPI_STATUS_INVALID_ARG;
  size_t name_length = strnlen(s_snapshot.name, sizeof(s_snapshot.name));
  size_t error_length = strnlen(s_snapshot.error, sizeof(s_snapshot.error));
  size_t text_length = strnlen(s_snapshot.output, sizeof(s_snapshot.output));
  size_t text_offset =
      text_length > SCRIPT_STATUS_TEXT_MAX ? text_length - SCRIPT_STATUS_TEXT_MAX : 0;
  text_length -= text_offset;
  size_t total = SCRIPT_STATUS_HEADER + name_length + error_length + text_length;
  if (capacity < total)
    return SPI_STATUS_ERROR;
  out[0] = s_snapshot.is_running;
  out[1] = s_snapshot.is_waiting_consent;
  out[2] = (uint8_t)s_snapshot.result;
  write_u32(out + 3, s_snapshot.generation);
  write_u32(out + 7, s_snapshot.requested_caps);
  out[11] = (uint8_t)name_length;
  out[12] = (uint8_t)error_length;
  out[13] = (uint8_t)text_length;
  out[14] = (uint8_t)(text_length >> BITS_PER_BYTE);
  out[15] = text_offset != 0;
  memcpy(out + SCRIPT_STATUS_HEADER, s_snapshot.name, name_length);
  memcpy(out + SCRIPT_STATUS_HEADER + name_length, s_snapshot.error, error_length);
  memcpy(out + SCRIPT_STATUS_HEADER + name_length + error_length,
         s_snapshot.output + text_offset,
         text_length);
  *out_length = (uint16_t)total;
  return SPI_STATUS_OK;
}
