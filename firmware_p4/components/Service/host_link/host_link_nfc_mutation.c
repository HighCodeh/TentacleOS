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

#include "host_link_nfc_mutation.h"

#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_control.h"
#include "nfc_library.h"
#include "nfc_store.h"
#include "nfc_archive.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "vfs_sdcard.h"

#define MUTATION_STACK_BYTES     6144U
#define FILENAME_BYTES           128U
#define STEM_BYTES               32U
#define RENAME_HEADER_BYTES      2U
#define DELETE_HEADER_BYTES      1U
#define NFC_EXTENSION_BYTES      4U
#define RECORD_BYTES             50U
#define RECORD_NAME_OFFSET       1U
#define RECORD_PROTOCOL_OFFSET   33U
#define RECORD_UID_LENGTH_OFFSET 34U
#define RECORD_UID_OFFSET        35U
#define STATUS_BYTES             6U
#define STATUS_ERROR_OFFSET      2U
#define SAVE_HEADER_BYTES        (sizeof(uint32_t) + sizeof(uint8_t))
#define CONTROL_BYTE_MIN         0x20U
#define CONTROL_BYTE_DELETE      0x7FU

static const char *TAG = "HOST_NFC_MUTATION";
static atomic_bool s_pending, s_cancel;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static nfc_store_info_t s_card;
static bool s_is_rename, s_is_file_delete, s_is_copy, s_is_save;
static hb_nfc_card_data_t s_identified_card;
static char s_filename[FILENAME_BYTES], s_stem[STEM_BYTES];

bool host_nfc_mutation_is_active(void) {
  return atomic_load(&s_pending);
}

void host_nfc_mutation_stop(void) {
  if (host_nfc_mutation_is_active())
    atomic_store(&s_cancel, true);
}

static esp_err_t copy_archive(void) {
  char path[NFC_ARCHIVE_PATH_SIZE];
  int length = snprintf(path, sizeof(path), NFC_ARCHIVE_DIRECTORY "/%s", s_filename);
  if (length < 0 || (size_t)length >= sizeof(path))
    return ESP_ERR_INVALID_ARG;
  nfc_archive_t archive = {0};
  esp_err_t error = nfc_archive_load(path, &archive);
  if (error == ESP_OK) {
    if (atomic_load(&s_cancel))
      error = ESP_ERR_INVALID_STATE;
    else
      error = nfc_archive_export(&archive, path, sizeof(path));
  }
  nfc_archive_free(&archive);
  return error;
}

static esp_err_t save_identified(void) {
  const uint8_t *uid = s_identified_card.iso14443a.uid;
  size_t uid_length = s_identified_card.iso14443a.uid_len;
  bool is_type_a = true;
  switch (s_identified_card.protocol) {
    case HB_PROTO_ISO14443_3B:
    case HB_PROTO_ISO14443_4B:
      uid = s_identified_card.data.iso14443b.pupi;
      uid_length = sizeof(s_identified_card.data.iso14443b.pupi);
      is_type_a = false;
      break;
    case HB_PROTO_FELICA:
      uid = s_identified_card.data.felica.idm;
      uid_length = sizeof(s_identified_card.data.felica.idm);
      is_type_a = false;
      break;
    case HB_PROTO_ISO15693:
    case HB_PROTO_SLIX:
      uid = s_identified_card.data.iso15693.uid;
      uid_length = sizeof(s_identified_card.data.iso15693.uid);
      is_type_a = false;
      break;
    default:
      break;
  }
  if (uid_length == 0 || uid_length > sizeof(s_card.uid))
    return ESP_ERR_INVALID_ARG;
  int count = 0;
  esp_err_t error = nfc_store_count_checked(&count);
  if (error != ESP_OK)
    return error;
  for (int index = 0; index < count; ++index) {
    nfc_store_info_t existing = {0};
    error = nfc_store_get_info(index, &existing);
    if (error != ESP_OK)
      return error;
    if (strcmp(existing.name, s_stem) != 0)
      continue;
    // Never replace a richer saved payload with identification-only metadata.
    if (existing.protocol != s_identified_card.protocol || existing.uid_len != uid_length ||
        memcmp(existing.uid, uid, uid_length) != 0)
      return ESP_ERR_INVALID_STATE;
    return ESP_OK;
  }
  if (atomic_load(&s_cancel))
    return ESP_ERR_INVALID_STATE;
  const nfc_store_card_t card = {
      .name = s_stem,
      .protocol = s_identified_card.protocol,
      .uid = uid,
      .uid_len = (uint8_t)uid_length,
      .atqa = {is_type_a ? s_identified_card.iso14443a.atqa[0] : 0,
               is_type_a ? s_identified_card.iso14443a.atqa[1] : 0},
      .sak = is_type_a ? s_identified_card.iso14443a.sak : 0,
      .payload = (const uint8_t *)&s_identified_card,
      .payload_len = sizeof(s_identified_card),
  };
  return nfc_store_save(&card);
}

static void worker(void *context) {
  (void)context;
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (!atomic_load(&s_cancel)) {
    bool card_deleted = false;
    if (s_is_save)
      error = save_identified();
    else if (s_is_copy)
      error = copy_archive();
    else if (s_is_file_delete)
      error = nfc_library_delete_file(s_filename, &card_deleted);
    else
      error = s_is_rename ? nfc_library_rename_file(s_filename, s_stem)
                          : nfc_library_delete_card(&s_card);
  }
  memset(&s_identified_card, 0, sizeof(s_identified_card));
  vfs_sdcard_release();
  if (error == ESP_OK) {
    ESP_LOGI(TAG,
             "%s",
             s_is_save          ? "NFC identification saved"
             : s_is_copy        ? "NFC archive copy saved"
             : s_is_rename      ? "NFC archive renamed"
             : s_is_file_delete ? "NFC archive and linked data deleted"
                                : "Card and linked data deleted");
    led_signal_info();
  } else {
    ESP_LOGW(TAG, "NFC library change incomplete: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_pending, false);
  vTaskDelete(NULL);
}

uint8_t host_nfc_mutation_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length != 0 && request->payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_STORE_DELETE ||
      request->command == SPI_ID_NFC_ARCHIVE_RENAME ||
      request->command == SPI_ID_NFC_ARCHIVE_DELETE ||
      request->command == SPI_ID_NFC_ARCHIVE_COPY ||
      request->command == SPI_ID_NFC_IDENTIFIED_SAVE) {
    bool is_save = request->command == SPI_ID_NFC_IDENTIFIED_SAVE;
    bool is_copy = request->command == SPI_ID_NFC_ARCHIVE_COPY;
    bool is_rename = request->command == SPI_ID_NFC_ARCHIVE_RENAME;
    bool is_file_delete = request->command == SPI_ID_NFC_ARCHIVE_DELETE;
    if (request->capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    if (is_save) {
      if (request->length <= SAVE_HEADER_BYTES || request->payload[sizeof(uint32_t)] == 0 ||
          request->payload[sizeof(uint32_t)] >= STEM_BYTES ||
          request->length != SAVE_HEADER_BYTES + request->payload[sizeof(uint32_t)])
        return SPI_STATUS_INVALID_ARG;
      for (size_t index = SAVE_HEADER_BYTES; index < request->length; ++index)
        if (request->payload[index] < CONTROL_BYTE_MIN ||
            request->payload[index] == CONTROL_BYTE_DELETE || request->payload[index] == '/' ||
            request->payload[index] == '\\')
          return SPI_STATUS_INVALID_ARG;
    } else if (is_file_delete || is_copy) {
      if (request->length < DELETE_HEADER_BYTES || request->payload[0] == 0 ||
          request->payload[0] >= FILENAME_BYTES ||
          request->length != DELETE_HEADER_BYTES + request->payload[0] ||
          memchr(request->payload + DELETE_HEADER_BYTES, 0, request->payload[0]))
        return SPI_STATUS_INVALID_ARG;
    } else if (is_rename) {
      if (request->length < RENAME_HEADER_BYTES || request->payload[0] == 0 ||
          request->payload[0] >= FILENAME_BYTES || request->payload[1] == 0 ||
          request->payload[1] >= STEM_BYTES ||
          request->length != RENAME_HEADER_BYTES + request->payload[0] + request->payload[1] ||
          memchr(request->payload + RENAME_HEADER_BYTES, 0, request->length - RENAME_HEADER_BYTES))
        return SPI_STATUS_INVALID_ARG;
    } else {
      if (request->length != RECORD_BYTES || request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      const uint8_t *record = request->payload;
      if (record[0] >= NFC_STORE_MAX_ENTRIES || record[RECORD_UID_LENGTH_OFFSET] == 0 ||
          record[RECORD_UID_LENGTH_OFFSET] > sizeof(s_card.uid) ||
          memchr(record + RECORD_NAME_OFFSET, 0, sizeof(s_card.name)) == NULL)
        return SPI_STATUS_INVALID_ARG;
    }
    if (host_rf_is_active())
      return SPI_STATUS_BUSY;
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
      return SPI_STATUS_BUSY;
    if (!vfs_sdcard_try_acquire()) {
      atomic_store(&s_pending, false);
      return SPI_STATUS_BUSY;
    }
    if (is_save) {
      uint32_t expected_ticket = 0, current_ticket = 0;
      memcpy(&expected_ticket, request->payload, sizeof(expected_ticket));
      esp_err_t error = host_rf_identified_snapshot(&s_identified_card, &current_ticket);
      if (error != ESP_OK || expected_ticket == 0 || expected_ticket != current_ticket) {
        memset(&s_identified_card, 0, sizeof(s_identified_card));
        vfs_sdcard_release();
        atomic_store(&s_pending, false);
        return SPI_STATUS_INVALID_ARG;
      }
      size_t name_length = request->payload[sizeof(uint32_t)];
      memcpy(s_stem, request->payload + SAVE_HEADER_BYTES, name_length);
      s_stem[name_length] = 0;
    } else if (is_file_delete || is_copy) {
      memcpy(s_filename, request->payload + DELETE_HEADER_BYTES, request->payload[0]);
      s_filename[request->payload[0]] = 0;
      size_t filename_length = strlen(s_filename);
      if (!vfs_sdcard_is_mounted() || strpbrk(s_filename, "/\\\r\n") || strstr(s_filename, "..") ||
          filename_length < NFC_EXTENSION_BYTES ||
          strcasecmp(s_filename + filename_length - NFC_EXTENSION_BYTES, ".nfc") != 0) {
        vfs_sdcard_release();
        atomic_store(&s_pending, false);
        return SPI_STATUS_INVALID_ARG;
      }
    } else if (is_rename) {
      memcpy(s_filename, request->payload + RENAME_HEADER_BYTES, request->payload[0]);
      s_filename[request->payload[0]] = 0;
      memcpy(s_stem,
             request->payload + RENAME_HEADER_BYTES + request->payload[0],
             request->payload[1]);
      s_stem[request->payload[1]] = 0;
      if (!vfs_sdcard_is_mounted() || strpbrk(s_filename, "/\\\r\n") || strstr(s_filename, "..") ||
          strpbrk(s_stem, "/\\\r\n")) {
        vfs_sdcard_release();
        atomic_store(&s_pending, false);
        return SPI_STATUS_INVALID_ARG;
      }
    } else {
      const uint8_t *record = request->payload;
      nfc_store_info_t card;
      esp_err_t error =
          vfs_sdcard_is_mounted() ? nfc_store_get_info(record[0], &card) : ESP_ERR_INVALID_STATE;
      if (error != ESP_OK || card.uid_len != record[RECORD_UID_LENGTH_OFFSET] ||
          (unsigned)card.protocol != record[RECORD_PROTOCOL_OFFSET] ||
          memcmp(card.uid, record + RECORD_UID_OFFSET, record[RECORD_UID_LENGTH_OFFSET]) != 0 ||
          memcmp(card.name, record + RECORD_NAME_OFFSET, sizeof(card.name)) != 0) {
        vfs_sdcard_release();
        atomic_store(&s_pending, false);
        return SPI_STATUS_ERROR;
      }
      s_card = card;
    }
    s_is_save = is_save;
    s_is_copy = is_copy;
    s_is_rename = is_rename;
    s_is_file_delete = is_file_delete;
    atomic_store(&s_cancel, false);
    atomic_store(&s_error, ESP_OK);
    // NVS writes can disable caches: this transient worker requires internal stack RAM.
    if (xTaskCreatePinnedToCore(worker,
                                "host_nfc_mutation",
                                MUTATION_STACK_BYTES,
                                NULL,
                                SYS_PRIO_SERVICE_LO,
                                NULL,
                                SYS_CORE_RADIO) != pdPASS) {
      memset(&s_identified_card, 0, sizeof(s_identified_card));
      ESP_LOGE(TAG, "Cannot create NFC library worker");
      led_signal_error();
      vfs_sdcard_release();
      atomic_store(&s_pending, false);
      return SPI_STATUS_ERROR;
    }
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(request->out, &s_ticket, sizeof(s_ticket));
    request->out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_NFC_STORE_DELETE_STATUS &&
      request->command != SPI_ID_NFC_STORE_DELETE_STOP)
    return SPI_STATUS_UNSUPPORTED;
  const bool is_session_stop =
      request->command == SPI_ID_NFC_STORE_DELETE_STOP && request->length == 0;
  uint32_t ticket = 0;
  if (!is_session_stop) {
    if (request->length != sizeof(ticket))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&ticket, request->payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (request->capacity < STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (request->command == SPI_ID_NFC_STORE_DELETE_STOP)
    host_nfc_mutation_stop();
  bool pending = atomic_load(&s_pending);
  int32_t error = pending ? ESP_OK : atomic_load(&s_error);
  request->out[0] = pending;
  request->out[1] = (pending || error != ESP_OK) && atomic_load(&s_cancel);
  memcpy(request->out + STATUS_ERROR_OFFSET, &error, sizeof(error));
  request->out_length = STATUS_BYTES;
  return SPI_STATUS_OK;
}
