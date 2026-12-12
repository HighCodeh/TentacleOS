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

#include "host_link_apdu.h"

#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "host_link_nfc_mutation.h"
#include "host_link_nfc_protocol.h"
#include "led_control.h"
#include "nfc_apdu_lab.h"
#include "spi_protocol.h"

#define APDU_STATUS_BYTES             68U
#define APDU_HISTORY_HEADER           26U
#define APDU_SUBMIT_HEADER            5U
#define APDU_HISTORY_REQUEST          5U
#define APDU_LEASE_US                 10000000LL
#define APDU_STATE_OFFSET             5U
#define APDU_PROTOCOL_OFFSET          6U
#define APDU_FLAGS_OFFSET             7U
#define APDU_ERROR_OFFSET             8U
#define APDU_SEQUENCE_OFFSET          12U
#define APDU_COUNT_OFFSET             16U
#define APDU_ID_LENGTH_OFFSET         17U
#define APDU_ATS_LENGTH_OFFSET        18U
#define APDU_FWI_OFFSET               19U
#define APDU_FRAME_OFFSET             20U
#define APDU_REGULATOR_OFFSET         22U
#define APDU_AMPLITUDE_OFFSET         24U
#define APDU_ID_OFFSET                25U
#define APDU_ATS_OFFSET               35U
#define APDU_HISTORY_TX_OFFSET        16U
#define APDU_HISTORY_RX_OFFSET        18U
#define APDU_HISTORY_SW_OFFSET        20U
#define APDU_HISTORY_RISK_OFFSET      22U
#define APDU_HISTORY_FLAGS_OFFSET     23U
#define APDU_HISTORY_EXCHANGES_OFFSET 24U

static const char *TAG = "HOST_APDU";
static const uint8_t OWNER;
static uint32_t s_ticket;
static bool s_valid;
static int64_t s_last_poll;

bool host_apdu_is_active(void) {
  return nfc_apdu_lab_is_active_owned(&OWNER);
}

void host_apdu_disconnect(void) {
  (void)nfc_apdu_lab_request_stop_owned(&OWNER);
  s_valid = false;
}

void host_apdu_tick(void) {
  if (s_valid && host_apdu_is_active() && esp_timer_get_time() - s_last_poll >= APDU_LEASE_US) {
    (void)nfc_apdu_lab_request_stop_owned(&OWNER);
    s_last_poll = esp_timer_get_time();
    ESP_LOGW(TAG, "APDU status lease expired; stopping session");
    led_signal_warning();
  }
}

static uint8_t result_status(esp_err_t error) {
  if (error == ESP_OK)
    return SPI_STATUS_OK;
  ESP_LOGW(TAG, "APDU request failed: %s", esp_err_to_name(error));
  led_signal_warning();
  return error == ESP_ERR_INVALID_STATE || error == ESP_ERR_TIMEOUT ? SPI_STATUS_BUSY
                                                                    : SPI_STATUS_ERROR;
}

static uint8_t write_status(host_rf_request_t *request) {
  if (request->capacity < APDU_STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  nfc_apdu_lab_status_t value = {0};
  bool active = host_apdu_is_active();
  if (s_valid && nfc_apdu_lab_status_owned(&OWNER, &value) != ESP_OK)
    return SPI_STATUS_ERROR;
  uint8_t *out = request->out;
  memset(out, 0, APDU_STATUS_BYTES);
  if (s_valid)
    memcpy(out, &s_ticket, sizeof(s_ticket));
  out[sizeof(s_ticket)] = active;
  out[APDU_STATE_OFFSET] = value.state;
  out[APDU_PROTOCOL_OFFSET] = value.protocol;
  out[APDU_FLAGS_OFFSET] =
      value.trace_enabled | (value.regulator_manual << 1) | (value.regulator_current_limit << 2);
  int32_t error = value.error;
  memcpy(out + APDU_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + APDU_SEQUENCE_OFFSET, &value.latest_sequence, sizeof(value.latest_sequence));
  out[APDU_COUNT_OFFSET] = value.history_count;
  out[APDU_ID_LENGTH_OFFSET] = value.identifier_len;
  out[APDU_ATS_LENGTH_OFFSET] = value.ats_len;
  out[APDU_FWI_OFFSET] = value.fwi;
  memcpy(out + APDU_FRAME_OFFSET, &value.frame_size, sizeof(value.frame_size));
  memcpy(out + APDU_REGULATOR_OFFSET, &value.regulator_mv, sizeof(value.regulator_mv));
  out[APDU_AMPLITUDE_OFFSET] = value.rf_amplitude;
  memcpy(out + APDU_ID_OFFSET, value.identifier, sizeof(value.identifier));
  memcpy(out + APDU_ATS_OFFSET, value.ats, sizeof(value.ats));
  request->out_length = APDU_STATUS_BYTES;
  return SPI_STATUS_OK;
}

static uint8_t write_history(host_rf_request_t *request) {
  if (request->length != APDU_HISTORY_REQUEST)
    return SPI_STATUS_INVALID_ARG;
  nfc_apdu_lab_entry_t *entry =
      heap_caps_malloc(sizeof(*entry), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (entry == NULL) {
    ESP_LOGE(TAG, "Cannot allocate APDU history response in PSRAM");
    led_signal_error();
    return SPI_STATUS_ERROR;
  }
  uint8_t result = SPI_STATUS_INVALID_ARG;
  if (!nfc_apdu_lab_history_owned(&OWNER, request->payload[sizeof(s_ticket)], entry))
    goto cleanup;
  if (entry->tx_len > NFC_APDU_LAB_TX_MAX || entry->rx_len > NFC_APDU_LAB_RX_MAX ||
      APDU_HISTORY_HEADER + entry->tx_len + entry->rx_len > request->capacity)
    goto cleanup;
  uint8_t *out = request->out;
  memset(out, 0, APDU_HISTORY_HEADER);
  memcpy(out, &s_ticket, sizeof(s_ticket));
  memcpy(out + sizeof(s_ticket), &entry->sequence, sizeof(entry->sequence));
  int32_t error = entry->error;
  memcpy(out + APDU_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + APDU_SEQUENCE_OFFSET, &entry->elapsed_us, sizeof(entry->elapsed_us));
  uint16_t tx_length = entry->tx_len, rx_length = entry->rx_len;
  memcpy(out + APDU_HISTORY_TX_OFFSET, &tx_length, sizeof(tx_length));
  memcpy(out + APDU_HISTORY_RX_OFFSET, &rx_length, sizeof(rx_length));
  memcpy(out + APDU_HISTORY_SW_OFFSET, &entry->sw, sizeof(entry->sw));
  out[APDU_HISTORY_RISK_OFFSET] = entry->risk;
  out[APDU_HISTORY_FLAGS_OFFSET] =
      entry->le_corrected | (entry->truncated << 1) | (entry->session_recovered << 2);
  out[APDU_HISTORY_EXCHANGES_OFFSET] = entry->exchanges;
  memcpy(out + APDU_HISTORY_HEADER, entry->tx, entry->tx_len);
  memcpy(out + APDU_HISTORY_HEADER + entry->tx_len, entry->rx, entry->rx_len);
  request->out_length = APDU_HISTORY_HEADER + entry->tx_len + entry->rx_len;
  result = SPI_STATUS_OK;
cleanup:
  memset(entry, 0, sizeof(*entry));
  free(entry);
  return result;
}

uint8_t host_apdu_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length != 0 && request->payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_APDU_START) {
    if (request->length != 0 || request->capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    if (host_rf_is_active() || host_nfc_protocol_is_active() || host_nfc_mutation_is_active())
      return SPI_STATUS_BUSY;
    esp_err_t error = nfc_apdu_lab_start_owned(&OWNER);
    if (error != ESP_OK)
      return result_status(error);
    if (++s_ticket == 0)
      ++s_ticket;
    s_valid = true;
    s_last_poll = esp_timer_get_time();
    memcpy(request->out, &s_ticket, sizeof(s_ticket));
    request->out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  bool is_stop = request->command == SPI_ID_NFC_APDU_STOP;
  bool session_stop = is_stop && request->length == 0;
  if (!session_stop) {
    uint32_t ticket;
    if (!s_valid || request->length < sizeof(ticket))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&ticket, request->payload, sizeof(ticket));
    if (!ticket || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  s_last_poll = esp_timer_get_time();
  if (request->command == SPI_ID_NFC_APDU_HISTORY)
    return write_history(request);
  if (request->command == SPI_ID_NFC_APDU_SUBMIT) {
    if (request->length <= APDU_SUBMIT_HEADER ||
        request->length > APDU_SUBMIT_HEADER + NFC_APDU_LAB_TX_MAX ||
        request->payload[sizeof(s_ticket)] > 1)
      return SPI_STATUS_INVALID_ARG;
    return result_status(nfc_apdu_lab_submit_owned(&OWNER,
                                                   request->payload + APDU_SUBMIT_HEADER,
                                                   request->length - APDU_SUBMIT_HEADER,
                                                   request->payload[sizeof(s_ticket)] != 0));
  }
  if (!session_stop && request->length != sizeof(s_ticket))
    return SPI_STATUS_INVALID_ARG;
  if (request->command == SPI_ID_NFC_APDU_CLEAR)
    return result_status(nfc_apdu_lab_clear_history_owned(&OWNER));
  if (is_stop) {
    if (request->capacity < APDU_STATUS_BYTES)
      return SPI_STATUS_INVALID_ARG;
    (void)nfc_apdu_lab_request_stop_owned(&OWNER);
  } else if (request->command != SPI_ID_NFC_APDU_STATUS) {
    return SPI_STATUS_UNSUPPORTED;
  }
  return write_status(request);
}
