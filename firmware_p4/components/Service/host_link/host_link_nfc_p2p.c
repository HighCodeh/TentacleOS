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

#include "host_link_nfc_p2p.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"

#include "host_link.h"
#include "nfc_p2p_service.h"
#include "spi_protocol.h"

#define P2P_TICKET_BYTES    4U
#define P2P_STATUS_BYTES    20U
#define P2P_VERSION_OFFSET  4U
#define P2P_RUNNING_OFFSET  5U
#define P2P_STATE_OFFSET    6U
#define P2P_PAYLOAD_OFFSET  7U
#define P2P_ERROR_OFFSET    8U
#define P2P_MIU_OFFSET      12U
#define P2P_ATTEMPTS_OFFSET 14U
#define P2P_NDEF_OFFSET     16U
#define P2P_RESPONSE_OFFSET 18U

static const char *TAG = "HOST_NFC_P2P";
static atomic_bool s_owned;
static bool s_valid;
static uint32_t s_ticket;

bool host_nfc_p2p_is_active(void) {
  return atomic_load(&s_owned);
}

static bool stop(void) {
  if (!atomic_load(&s_owned))
    return false;
  nfc_p2p_service_cancel();
  nfc_p2p_status_t status;
  nfc_p2p_service_get_status(&status);
  if (!status.running)
    atomic_store(&s_owned, false);
  return status.running;
}

void host_nfc_p2p_disconnect(void) {
  s_valid = false;
  (void)stop();
}

uint8_t host_nfc_p2p_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL)
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_P2P_START) {
    if (request->length != 1 || request->payload == NULL ||
        request->payload[0] >= NFC_P2P_PAYLOAD_COUNT || request->capacity < P2P_TICKET_BYTES)
      return SPI_STATUS_INVALID_ARG;
    if (!host_link_operations_are_idle())
      return SPI_STATUS_BUSY;
    if (nfc_p2p_service_start((nfc_p2p_payload_t)request->payload[0]) != HB_NFC_OK)
      return SPI_STATUS_BUSY;
    atomic_store(&s_owned, true);
    if (++s_ticket == 0)
      ++s_ticket;
    s_valid = true;
    memcpy(request->out, &s_ticket, P2P_TICKET_BYTES);
    request->out_length = P2P_TICKET_BYTES;
    ESP_LOGD(TAG, "P2P session opened");
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_NFC_P2P_STATUS && request->command != SPI_ID_NFC_P2P_STOP)
    return SPI_STATUS_INVALID_ARG;
  if (request->length != P2P_TICKET_BYTES || request->payload == NULL)
    return SPI_STATUS_INVALID_ARG;
  uint32_t ticket;
  memcpy(&ticket, request->payload, P2P_TICKET_BYTES);
  if (!s_valid || ticket != s_ticket)
    return SPI_STATUS_INVALID_ARG;
  if (request->command == SPI_ID_NFC_P2P_STOP) {
    if (request->capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    request->out[0] = stop();
    request->out_length = 1;
    return SPI_STATUS_OK;
  }
  if (request->capacity < P2P_STATUS_BYTES || !atomic_load(&s_owned))
    return SPI_STATUS_INVALID_ARG;
  nfc_p2p_status_t status;
  nfc_p2p_service_get_status(&status);
  memset(request->out, 0, P2P_STATUS_BYTES);
  memcpy(request->out, &s_ticket, P2P_TICKET_BYTES);
  request->out[P2P_VERSION_OFFSET] = 1;
  request->out[P2P_RUNNING_OFFSET] = status.running;
  request->out[P2P_STATE_OFFSET] = status.state;
  request->out[P2P_PAYLOAD_OFFSET] = status.payload;
  int32_t error = status.error;
  memcpy(request->out + P2P_ERROR_OFFSET, &error, sizeof(error));
  memcpy(request->out + P2P_MIU_OFFSET, &status.negotiated_miu, sizeof(status.negotiated_miu));
  memcpy(request->out + P2P_ATTEMPTS_OFFSET, &status.attempts, sizeof(status.attempts));
  memcpy(request->out + P2P_NDEF_OFFSET, &status.ndef_len, sizeof(status.ndef_len));
  request->out[P2P_RESPONSE_OFFSET] = status.snep_response;
  request->out_length = P2P_STATUS_BYTES;
  return SPI_STATUS_OK;
}
