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

#include "host_link_emv.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "host_link_apdu.h"
#include "host_link_nfc_mutation.h"
#include "host_link_nfc_protocol.h"
#include "led_control.h"
#include "nfc_emv_service.h"
#include "spi_protocol.h"

#define EMV_STATUS_BYTES        32U
#define EMV_CARD_HEADER         84U
#define EMV_FILENAME_MAX        109U
#define EMV_CARD_REQUEST        5U
#define EMV_UID_CAPACITY        10U
#define EMV_FIELD_LIMIT         27U
#define EMV_LOG_VALUE_LIMIT     6U
#define EMV_TICKET_BYTES        4U
#define EMV_ACTIVE_OFFSET       4U
#define EMV_CANCELLED_OFFSET    5U
#define EMV_STAGE_OFFSET        6U
#define EMV_FAILED_STAGE_OFFSET 7U
#define EMV_ERROR_OFFSET        8U
#define EMV_SW_OFFSET           12U
#define EMV_APP_COUNT_OFFSET    14U
#define EMV_UID_LENGTH_OFFSET   15U
#define EMV_UID_OFFSET          16U
#define EMV_CARD_INDEX_OFFSET   4U
#define EMV_COMPLETE_OFFSET     5U
#define EMV_AID_LENGTH_OFFSET   6U
#define EMV_LOG_COUNT_OFFSET    7U
#define EMV_RECORDS_OFFSET      14U
#define EMV_PRIORITY_OFFSET     16U
#define EMV_LABEL_OFFSET        17U
#define EMV_LABEL_END           33U
#define EMV_AID_OFFSET          34U
#define EMV_SAVED_OFFSET        50U
#define EMV_SAVED_CAPACITY      32U
#define EMV_SAVED_END           81U
#define EMV_PDOL_OFFSET         82U

static const char *TAG = "HOST_EMV";
static const uint8_t OWNER;
static uint32_t s_ticket;
static bool s_valid;

typedef struct {
  uint8_t *data;
  size_t capacity;
  size_t length;
} host_emv_writer_t;

typedef struct {
  nfc_emv_service_status_t status;
  nfc_emv_card_t card;
} host_emv_snapshot_t;

bool host_emv_is_active(void) {
  return nfc_emv_service_is_active(&OWNER);
}

void host_emv_disconnect(void) {
  (void)nfc_emv_service_cancel(&OWNER);
  s_valid = false;
}

static bool append_field(host_emv_writer_t *writer, const uint8_t *data, uint8_t length) {
  if (writer->length + 1U + length > writer->capacity)
    return false;
  writer->data[writer->length++] = length;
  memcpy(writer->data + writer->length, data, length);
  writer->length += length;
  return true;
}

static uint8_t encode_card(host_rf_request_t *request, const host_emv_snapshot_t *snapshot) {
  const emv_profile_t *profile = &snapshot->card.profile;
  uint8_t index = request->payload[EMV_TICKET_BYTES];
  if (request->capacity < EMV_CARD_HEADER || profile->app.aid_len > EMV_AID_MAX_LEN ||
      profile->log_count > EMV_LOG_COUNT)
    return SPI_STATUS_INVALID_ARG;
  uint8_t *out = request->out;
  memset(out, 0, EMV_CARD_HEADER);
  memcpy(out, &s_ticket, sizeof(s_ticket));
  out[EMV_CARD_INDEX_OFFSET] = index;
  out[EMV_COMPLETE_OFFSET] = profile->is_complete;
  out[EMV_AID_LENGTH_OFFSET] = profile->app.aid_len;
  out[EMV_LOG_COUNT_OFFSET] = profile->log_count;
  int32_t error = snapshot->status.result.app_error[index];
  memcpy(out + EMV_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + EMV_SW_OFFSET, &profile->status, sizeof(profile->status));
  memcpy(out + EMV_RECORDS_OFFSET, &profile->records_read, sizeof(profile->records_read));
  out[EMV_PRIORITY_OFFSET] = profile->app.priority;
  memcpy(out + EMV_LABEL_OFFSET, profile->app.label, sizeof(profile->app.label));
  out[EMV_LABEL_END] = 0;
  memcpy(out + EMV_AID_OFFSET, profile->app.aid, profile->app.aid_len);
  memcpy(out + EMV_SAVED_OFFSET, snapshot->status.result.saved[index], EMV_SAVED_CAPACITY);
  out[EMV_SAVED_END] = 0;
  memcpy(out + EMV_PDOL_OFFSET, &profile->app.pdol_size, sizeof(profile->app.pdol_size));
  host_emv_writer_t writer = {
      .data = out, .capacity = request->capacity, .length = EMV_CARD_HEADER};
  for (size_t field = 0; field < EMV_FIELD_COUNT; field++) {
    if (profile->length[field] > EMV_FIELD_LIMIT ||
        !append_field(&writer, profile->value[field], profile->length[field]))
      return SPI_STATUS_INVALID_ARG;
  }
  for (size_t record = 0; record < profile->log_count; record++) {
    const emv_log_t *log = &profile->logs[record];
    for (size_t field = 0; field < EMV_LOG_FIELDS; field++) {
      if (log->length[field] > EMV_LOG_VALUE_LIMIT ||
          !append_field(&writer, log->value[field], log->length[field]))
        return SPI_STATUS_INVALID_ARG;
    }
  }
  request->out_length = writer.length;
  return SPI_STATUS_OK;
}

uint8_t host_emv_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length && request->payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_EMV_START) {
    if (request->length > EMV_FILENAME_MAX || request->capacity < sizeof(s_ticket) ||
        (request->length && memchr(request->payload, 0, request->length)))
      return SPI_STATUS_INVALID_ARG;
    if (host_rf_is_active() || host_apdu_is_active() || host_nfc_protocol_is_active() ||
        host_nfc_mutation_is_active())
      return SPI_STATUS_BUSY;
    char filename[EMV_FILENAME_MAX + 1U] = {0};
    if (request->length)
      memcpy(filename, request->payload, request->length);
    esp_err_t error = nfc_emv_service_start(&OWNER, request->length ? filename : NULL);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Cannot start inspector: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    s_valid = true;
    memcpy(request->out, &s_ticket, sizeof(s_ticket));
    request->out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  bool is_stop = request->command == SPI_ID_NFC_EMV_STOP;
  bool empty_stop = is_stop && request->length == 0;
  bool is_card = request->command == SPI_ID_NFC_EMV_CARD;
  if (!empty_stop) {
    uint32_t ticket;
    if (!s_valid || request->length != (is_card ? EMV_CARD_REQUEST : sizeof(ticket)))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&ticket, request->payload, sizeof(ticket));
    if (!ticket || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (!is_card && !is_stop && request->command != SPI_ID_NFC_EMV_STATUS)
    return SPI_STATUS_UNSUPPORTED;
  if (request->capacity < (is_card ? EMV_CARD_HEADER : EMV_STATUS_BYTES))
    return SPI_STATUS_INVALID_ARG;
  if (is_stop)
    (void)nfc_emv_service_cancel(&OWNER);
  host_emv_snapshot_t *snapshot =
      heap_caps_calloc(1, sizeof(*snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (snapshot == NULL) {
    ESP_LOGE(TAG, "Cannot allocate inspector snapshot in PSRAM");
    led_signal_error();
    return SPI_STATUS_ERROR;
  }
  uint8_t result = SPI_STATUS_ERROR;
  if (s_valid && nfc_emv_service_status(&OWNER, &snapshot->status) != ESP_OK)
    goto cleanup;
  if (is_card) {
    uint8_t index = request->payload[EMV_TICKET_BYTES];
    if (snapshot->status.running || index >= snapshot->status.result.app_count ||
        index >= NFC_EMV_SERVICE_MAX_APPS) {
      result = SPI_STATUS_INVALID_ARG;
      goto cleanup;
    }
    if (nfc_emv_service_card(&OWNER, index, &snapshot->card) != ESP_OK)
      goto cleanup;
    result = encode_card(request, snapshot);
    goto cleanup;
  }
  if (snapshot->status.result.card.uid_len > EMV_UID_CAPACITY)
    goto cleanup;
  uint8_t *out = request->out;
  memset(out, 0, EMV_STATUS_BYTES);
  if (s_valid)
    memcpy(out, &s_ticket, sizeof(s_ticket));
  out[EMV_ACTIVE_OFFSET] = host_emv_is_active();
  out[EMV_CANCELLED_OFFSET] = snapshot->status.cancelled;
  out[EMV_STAGE_OFFSET] = snapshot->status.stage;
  out[EMV_FAILED_STAGE_OFFSET] = snapshot->status.result.failed_stage;
  int32_t error = snapshot->status.result.err;
  memcpy(out + EMV_ERROR_OFFSET, &error, sizeof(error));
  memcpy(out + EMV_SW_OFFSET,
         &snapshot->status.result.ppse_sw,
         sizeof(snapshot->status.result.ppse_sw));
  out[EMV_APP_COUNT_OFFSET] = snapshot->status.result.app_count;
  out[EMV_UID_LENGTH_OFFSET] = snapshot->status.result.card.uid_len;
  memcpy(out + EMV_UID_OFFSET, snapshot->status.result.card.uid, out[EMV_UID_LENGTH_OFFSET]);
  request->out_length = EMV_STATUS_BYTES;
  result = SPI_STATUS_OK;
cleanup:
  memset(snapshot, 0, sizeof(*snapshot));
  free(snapshot);
  return result;
}
