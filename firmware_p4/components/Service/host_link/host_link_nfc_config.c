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

#include "host_link_nfc_config.h"

#include <string.h>

#include "esp_log.h"

#include "host_link.h"
#include "nfc_config_service.h"
#include "spi_protocol.h"

#define CONFIG_TICKET_BYTES         4U
#define CONFIG_REQUEST_BYTES        5U
#define CONFIG_STATUS_BYTES         32U
#define CONFIG_VERSION_OFFSET       4U
#define CONFIG_FLAGS_OFFSET         5U
#define CONFIG_IDENTITY_OFFSET      6U
#define CONFIG_AMPLITUDE_OFFSET     7U
#define CONFIG_REGULATOR_OFFSET     8U
#define CONFIG_CURRENT_LIMIT_OFFSET 10U
#define CONFIG_MANUAL_OFFSET        11U
#define CONFIG_ERROR_OFFSET         12U
#define CONFIG_REVISION_OFFSET      16U
#define CONFIG_GUARD_OFFSET         20U
#define CONFIG_FDT_OFFSET           24U
#define CONFIG_VALIDATE_OFFSET      28U
#define CONFIG_FLAG_RUNNING         1U
#define CONFIG_FLAG_READY           2U
#define CONFIG_FLAG_BUSY            4U
#define CONFIG_FLAG_STOPPING        8U
#define CONFIG_FLAG_FIELD           16U
#define CONFIG_FLAG_DIAGNOSTIC      32U

static const char *TAG = "HOST_NFC_CONFIG";
static const char s_owner;
static uint32_t s_ticket;
static bool s_valid;

bool host_nfc_config_is_active(void) {
  return nfc_config_service_is_active(&s_owner);
}

void host_nfc_config_disconnect(void) {
  (void)nfc_config_service_stop(&s_owner);
  s_valid = false;
}

uint8_t host_nfc_config_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL)
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_CONFIG_START) {
    if (request->length != 0 || request->capacity < CONFIG_TICKET_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (!host_link_operations_are_idle() || nfc_config_service_is_active(NULL))
      return SPI_STATUS_BUSY;
    esp_err_t error = nfc_config_service_start(&s_owner);
    if (error != ESP_OK)
      return SPI_STATUS_BUSY;
    if (++s_ticket == 0)
      ++s_ticket;
    s_valid = true;
    ESP_LOGD(TAG, "Configuration session opened");
    memcpy(request->out, &s_ticket, CONFIG_TICKET_BYTES);
    request->out_length = CONFIG_TICKET_BYTES;
    return SPI_STATUS_OK;
  }
  bool is_submit = request->command == SPI_ID_NFC_CONFIG_SUBMIT;
  if (request->command != SPI_ID_NFC_CONFIG_STATUS && request->command != SPI_ID_NFC_CONFIG_STOP &&
      !is_submit)
    return SPI_STATUS_INVALID_ARG;
  if (request->payload == NULL ||
      request->length != (is_submit ? CONFIG_REQUEST_BYTES : CONFIG_TICKET_BYTES))
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket;
  memcpy(&ticket, request->payload, sizeof(ticket));
  if (!s_valid || ticket != s_ticket)
    return SPI_STATUS_INVALID_ARG;
  if (is_submit) {
    uint8_t operation = request->payload[CONFIG_TICKET_BYTES];
    if (operation >= NFC_CONFIG_OPERATION_COUNT)
      return SPI_STATUS_INVALID_ARG;
    return nfc_config_service_request(&s_owner, (nfc_config_operation_t)operation) == ESP_OK
               ? SPI_STATUS_OK
               : SPI_STATUS_BUSY;
  }
  if (request->command == SPI_ID_NFC_CONFIG_STOP)
    return nfc_config_service_stop(&s_owner) == ESP_OK ? SPI_STATUS_OK : SPI_STATUS_BUSY;
  if (request->capacity < CONFIG_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  nfc_config_status_t status;
  if (nfc_config_service_status(&s_owner, &status) != ESP_OK)
    return SPI_STATUS_BUSY;
  uint8_t *out = request->out;
  memset(out, 0, CONFIG_STATUS_BYTES);
  memcpy(out, &s_ticket, CONFIG_TICKET_BYTES);
  out[CONFIG_VERSION_OFFSET] = 1;
  out[CONFIG_FLAGS_OFFSET] =
      (status.running ? CONFIG_FLAG_RUNNING : 0) | (status.ready ? CONFIG_FLAG_READY : 0) |
      (status.busy ? CONFIG_FLAG_BUSY : 0) | (status.stopping ? CONFIG_FLAG_STOPPING : 0) |
      (status.field_on ? CONFIG_FLAG_FIELD : 0) |
      (status.diagnostic_valid ? CONFIG_FLAG_DIAGNOSTIC : 0);
  out[CONFIG_IDENTITY_OFFSET] = status.identity;
  out[CONFIG_AMPLITUDE_OFFSET] = status.amplitude;
  memcpy(out + CONFIG_REGULATOR_OFFSET, &status.regulator_mv, sizeof(status.regulator_mv));
  out[CONFIG_CURRENT_LIMIT_OFFSET] = status.current_limit;
  out[CONFIG_MANUAL_OFFSET] = status.manual_regulator;
  int32_t error = status.error;
  memcpy(out + CONFIG_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + CONFIG_REVISION_OFFSET, &status.revision, sizeof(status.revision));
  memcpy(out + CONFIG_GUARD_OFFSET, &status.guard_time_us, sizeof(status.guard_time_us));
  memcpy(out + CONFIG_FDT_OFFSET, &status.fdt_min_us, sizeof(status.fdt_min_us));
  out[CONFIG_VALIDATE_OFFSET] = status.validate_fdt;
  request->out_length = CONFIG_STATUS_BYTES;
  return SPI_STATUS_OK;
}
