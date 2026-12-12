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

#include "host_link_nfc_protocol.h"

#include <string.h>

#include "esp_log.h"

#include "host_link_nfc_mutation.h"
#include "led_control.h"
#include "nfc_protocol_service.h"
#include "nfc_mfc_ndef.h"
#include "spi_protocol.h"

#define SLIX_REQUEST_BYTES \
  (2U + NFC_PROTOCOL_SLIX_PASSWORD_COUNT * NFC_PROTOCOL_SLIX_PASSWORD_BYTES)
#define KEY_REQUEST_BYTES    (2U + NFC_PROTOCOL_READ_KEY_BYTES)
#define KEY_PRESENT_FLAG     1U
#define KEY_SECURE_FLAG      2U
#define KEY_OFFSET           2U
#define PAGE_REQUEST_BYTES   6U
#define PAGE_HEADER_BYTES    8U
#define PAGE_TEXT_BYTES      768U
#define STATUS_HEADER_BYTES  12U
#define STATUS_HEADING_BYTES 32U
#define STATUS_LINE_BYTES    64U
#define STATUS_LINE_COUNT    7U
#define STATUS_BYTES \
  (STATUS_HEADER_BYTES + STATUS_HEADING_BYTES + STATUS_LINE_BYTES * STATUS_LINE_COUNT)
#define STATUS_ERROR_OFFSET     8U
#define STATUS_RUNNING_OFFSET   4U
#define STATUS_STATE_OFFSET     5U
#define STATUS_OPERATION_OFFSET 6U
#define STATUS_LINES_OFFSET     7U

static const char *TAG = "HOST_NFC_PROTOCOL";
static const uint8_t OWNER;
static uint32_t s_ticket;
static uint8_t s_operation;
static bool s_has_session;
static const nfc_protocol_op_t READ_OPERATIONS[] = {
    NFC_PROTOCOL_OP_ULTRALIGHT,
    NFC_PROTOCOL_OP_NDEF,
    NFC_PROTOCOL_OP_ISO15693,
    NFC_PROTOCOL_OP_FELICA,
    NFC_PROTOCOL_OP_DESFIRE,
    NFC_PROTOCOL_OP_ST25TB,
    NFC_PROTOCOL_OP_SLIX,
    NFC_PROTOCOL_OP_NTAG4XX,
    NFC_PROTOCOL_OP_TEXKOM,
    NFC_PROTOCOL_OP_PLUS,
};
static const nfc_protocol_op_t FILE_OPERATIONS[] = {
    NFC_PROTOCOL_OP_UL_LOAD,
    NFC_PROTOCOL_OP_DESFIRE_LOAD,
    NFC_PROTOCOL_OP_FELICA_LOAD,
    NFC_PROTOCOL_OP_NTAG4XX_LOAD,
    NFC_PROTOCOL_OP_T4T_LOAD,
    NFC_PROTOCOL_OP_V_LOAD,
    NFC_PROTOCOL_OP_CLASSIC_LOAD,
    NFC_PROTOCOL_OP_PLUS_LOAD,
};
static const nfc_protocol_op_t EMULATE_OPERATIONS[] = {
    NFC_PROTOCOL_OP_UL_EMULATE,
    NFC_PROTOCOL_OP_DESFIRE_EMULATE,
    NFC_PROTOCOL_OP_FELICA_EMULATE,
    NFC_PROTOCOL_OP_NTAG4XX_EMULATE,
    NFC_PROTOCOL_OP_T4T_EMULATE,
    NFC_PROTOCOL_OP_V_EMULATE,
    NFC_PROTOCOL_OP_CLASSIC_EMULATE,
    NFC_PROTOCOL_OP_PLUS_EMULATE,
};
#define EMULATE_OPERATION_BASE   15U
#define T4T_CREATE_SELECTOR      46U
#define T4T_CREATE_REQUEST_BYTES 2U
#define T4T_CREATE_CONFIRMED     1U
#define T4T_LOAD_SELECTOR        14U
#define T4T_WRITE_SELECTOR       20U
#define SLIX_EMULATE_SELECTOR    21U
#define TEXKOM_EMULATE_SELECTOR  22U
#define UL_EMULATE_SELECTOR      15U
#define DESFIRE_EMULATE_SELECTOR 16U
#define FELICA_EMULATE_SELECTOR  17U
#define NTAG4XX_EMULATE_SELECTOR 18U
static const uint8_t READ_EMULATE_SELECTORS[] = {
    UL_EMULATE_SELECTOR,
    0,
    0,
    FELICA_EMULATE_SELECTOR,
    DESFIRE_EMULATE_SELECTOR,
    0,
    SLIX_EMULATE_SELECTOR,
    NTAG4XX_EMULATE_SELECTOR,
    TEXKOM_EMULATE_SELECTOR,
    0,
};
#define PLUS_MUTABLE_SELECTOR         29U
#define PLUS_SAVE_SELECTOR            30U
#define PLUS_WRITE_ENCRYPTED_SELECTOR 31U
#define PLUS_WRITE_PLAIN_SELECTOR     32U
#define CLASSIC_DUMP_WRITE_SELECTOR   37U
#define CLASSIC_TEXT_WRITE_SELECTOR   38U
#define UL_AES_WRITE_SELECTOR         35U
#define UL_AES_WRITE_KEY_SELECTOR     36U
#define UL_LOAD_SELECTOR              10U
#define SLIX_WRITE_SELECTOR           34U
#define ST25TB_WRITE_SELECTOR         33U
#define ST25TB_READ_SELECTOR          5U
#define ST25TB_WRITE_REQUEST_BYTES    10U
#define ST25TB_WRITE_BLOCK_OFFSET     5U
#define ST25TB_WRITE_DATA_OFFSET      6U
#define PROFILE_ACTION_BYTES          5U
#define PLUS_LOAD_SELECTOR            27U
#define PLUS_EMULATE_SELECTOR         28U
#define PLUS_FILE_INDEX               7U
#define CLASSIC_LOAD_SELECTOR         25U
#define CLASSIC_EMULATE_SELECTOR      26U
#define CLASSIC_FILE_INDEX            6U
#define V_STORE_LOAD_SELECTOR         39U
#define V_MUTABLE_SELECTOR            40U
#define V_SAVE_SELECTOR               41U
#define CLASSIC_READ_SELECTOR         42U
#define CLASSIC_SAVE_SELECTOR         43U
#define CLASSIC_RELEASE_SELECTOR      44U
#define MATCHING_FILE_SELECTOR        45U
#define MATCHING_FILE_HEADER_BYTES    14U
#define MATCHING_FILE_UID_OFFSET      4U
#define TEXKOM_LOAD_SELECTOR          24U
#define CARD_REQUEST_BYTES            51U
#define CARD_INDEX_OFFSET             1U
#define CARD_NAME_OFFSET              2U
#define CARD_PROTOCOL_OFFSET          34U
#define CARD_UID_LENGTH_OFFSET        35U
#define CARD_UID_OFFSET               36U
#define CARD_ATQA_OFFSET              46U
#define CARD_SAK_OFFSET               48U
#define CARD_LENGTH_OFFSET            49U
#define V_LOAD_SELECTOR               23U
#define V_FILE_INDEX                  5U
#define FILE_NAME_BYTES               110U
#define FILE_REQUEST_MIN_BYTES        2U
#define FILE_OPERATION_BASE           10U
#define FILE_OPERATION_COUNT          (sizeof(FILE_OPERATIONS) / sizeof(FILE_OPERATIONS[0]))
#define READ_OPERATION_COUNT          (sizeof(READ_OPERATIONS) / sizeof(READ_OPERATIONS[0]))

bool host_nfc_protocol_is_active(void) {
  nfc_protocol_status_t status;
  return nfc_protocol_service_status_owned(&OWNER, &status) == ESP_OK && status.running;
}

void host_nfc_protocol_stop(void) {
  (void)nfc_protocol_service_cancel_owned(&OWNER);
}

void host_nfc_protocol_disconnect(void) {
  (void)nfc_protocol_service_release_owned(&OWNER);
  s_has_session = false;
  if (++s_ticket == 0)
    ++s_ticket;
}

uint8_t host_nfc_protocol_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length != 0 && request->payload == NULL))
    return SPI_STATUS_INVALID_ARG;
  request->out_length = 0;
  if (request->command == SPI_ID_NFC_PROTOCOL_START) {
    if (request->length > 0 && request->payload[0] == CLASSIC_RELEASE_SELECTOR) {
      if (request->length != PROFILE_ACTION_BYTES || request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      uint32_t ticket;
      memcpy(&ticket, request->payload + 1, sizeof(ticket));
      if (ticket == 0 || ticket != s_ticket ||
          (s_operation != CLASSIC_READ_SELECTOR && s_operation != CLASSIC_SAVE_SELECTOR))
        return SPI_STATUS_INVALID_ARG;
      if (s_has_session) {
        nfc_protocol_status_t status;
        if (nfc_protocol_service_status_owned(&OWNER, &status) != ESP_OK)
          return SPI_STATUS_INVALID_ARG;
        if (status.running)
          return SPI_STATUS_BUSY;
        if (nfc_protocol_service_release_owned(&OWNER) != ESP_OK)
          return SPI_STATUS_ERROR;
        s_has_session = false;
      }
      memcpy(request->out, &ticket, sizeof(ticket));
      request->out_length = sizeof(ticket);
      return SPI_STATUS_OK;
    }

    if (request->length > 0 && (request->payload[0] == CLASSIC_READ_SELECTOR ||
                                request->payload[0] == CLASSIC_SAVE_SELECTOR ||
                                request->payload[0] == T4T_CREATE_SELECTOR)) {
      const bool is_create = request->payload[0] == T4T_CREATE_SELECTOR;
      const bool is_save = request->payload[0] == CLASSIC_SAVE_SELECTOR;
      if (request->length != (is_create ? T4T_CREATE_REQUEST_BYTES
                              : is_save ? PROFILE_ACTION_BYTES
                                        : 1U) ||
          request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      if (is_create && request->payload[1] != T4T_CREATE_CONFIRMED)
        return SPI_STATUS_INVALID_ARG;
      if (is_save) {
        uint32_t ticket;
        memcpy(&ticket, request->payload + 1, sizeof(ticket));
        if (!s_has_session || ticket == 0 || ticket != s_ticket ||
            (s_operation != CLASSIC_READ_SELECTOR && s_operation != CLASSIC_SAVE_SELECTOR))
          return SPI_STATUS_INVALID_ARG;
      }
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      const esp_err_t error =
          nfc_protocol_service_start_owned(&OWNER,
                                           is_create ? NFC_PROTOCOL_OP_T4T_CREATE
                                           : is_save ? NFC_PROTOCOL_OP_CLASSIC_SAVE
                                                     : NFC_PROTOCOL_OP_CLASSIC_READ);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot start NFC capture/create action: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = request->payload[0];
      s_has_session = true;
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }

    if (request->length > 0 && (request->payload[0] == CLASSIC_DUMP_WRITE_SELECTOR ||
                                request->payload[0] == CLASSIC_TEXT_WRITE_SELECTOR)) {
      bool is_text = request->payload[0] == CLASSIC_TEXT_WRITE_SELECTOR;
      size_t size = request->length - 1;
      if (size == 0 || size > (is_text ? NFC_MFC_NDEF_TEXT_MAX : FILE_NAME_BYTES - 1) ||
          request->capacity < sizeof(s_ticket) || memchr(request->payload + 1, 0, size) != NULL)
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      char input[NFC_MFC_NDEF_TEXT_MAX + 1];
      memcpy(input, request->payload + 1, size);
      input[size] = 0;
      esp_err_t error = is_text ? nfc_protocol_service_write_classic_text_owned(&OWNER, input)
                                : nfc_protocol_service_start_file_owned(
                                      &OWNER, NFC_PROTOCOL_OP_CLASSIC_WRITE_DUMP, input);
      memset(input, 0, sizeof(input));
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot start Classic write: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = request->payload[0];
      s_has_session = true;
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }
    if (request->length > 0 && request->payload[0] == ST25TB_WRITE_SELECTOR) {
      if (request->length != ST25TB_WRITE_REQUEST_BYTES || request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      uint32_t ticket;
      memcpy(&ticket, request->payload + 1, sizeof(ticket));
      if (!s_has_session || ticket == 0 || ticket != s_ticket ||
          s_operation != ST25TB_READ_SELECTOR)
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      esp_err_t error =
          nfc_protocol_service_write_st25tb_owned(&OWNER,
                                                  request->payload[ST25TB_WRITE_BLOCK_OFFSET],
                                                  request->payload + ST25TB_WRITE_DATA_OFFSET);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot start ST25TB write: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = ST25TB_WRITE_SELECTOR;
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }
    if (request->length > 0 &&
        (request->payload[0] == V_MUTABLE_SELECTOR || request->payload[0] == V_SAVE_SELECTOR)) {
      if (request->length != PROFILE_ACTION_BYTES || request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      uint32_t ticket;
      memcpy(&ticket, request->payload + 1, sizeof(ticket));
      bool is_save = request->payload[0] == V_SAVE_SELECTOR;
      if (!s_has_session || ticket == 0 || ticket != s_ticket ||
          (is_save ? (s_operation != V_MUTABLE_SELECTOR && s_operation != V_SAVE_SELECTOR)
                   : s_operation != V_LOAD_SELECTOR))
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      esp_err_t error = is_save ? nfc_protocol_service_save_v_owned(&OWNER)
                                : nfc_protocol_service_emulate_v_file_owned(&OWNER, true);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot start NFC-V profile action: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = request->payload[0];
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }
    if (request->length > 0 && (request->payload[0] == PLUS_MUTABLE_SELECTOR ||
                                request->payload[0] == PLUS_SAVE_SELECTOR ||
                                request->payload[0] == PLUS_WRITE_ENCRYPTED_SELECTOR ||
                                request->payload[0] == PLUS_WRITE_PLAIN_SELECTOR ||
                                request->payload[0] == SLIX_WRITE_SELECTOR ||
                                request->payload[0] == UL_AES_WRITE_SELECTOR ||
                                request->payload[0] == UL_AES_WRITE_KEY_SELECTOR)) {
      if (request->length != PROFILE_ACTION_BYTES || request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      uint32_t ticket;
      memcpy(&ticket, request->payload + 1, sizeof(ticket));
      bool is_save = request->payload[0] == PLUS_SAVE_SELECTOR;
      bool is_aes = request->payload[0] == UL_AES_WRITE_SELECTOR ||
                    request->payload[0] == UL_AES_WRITE_KEY_SELECTOR;
      bool is_slix = request->payload[0] == SLIX_WRITE_SELECTOR;
      if (!s_has_session || ticket == 0 || ticket != s_ticket ||
          (is_save ? (s_operation != PLUS_MUTABLE_SELECTOR && s_operation != PLUS_SAVE_SELECTOR)
                   : s_operation != (is_aes    ? UL_LOAD_SELECTOR
                                     : is_slix ? V_LOAD_SELECTOR
                                               : PLUS_LOAD_SELECTOR)))
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      bool is_write = request->payload[0] == PLUS_WRITE_ENCRYPTED_SELECTOR ||
                      request->payload[0] == PLUS_WRITE_PLAIN_SELECTOR;
      esp_err_t error = is_aes    ? nfc_protocol_service_write_ul_aes_owned(
                                        &OWNER, request->payload[0] == UL_AES_WRITE_KEY_SELECTOR)
                        : is_slix ? nfc_protocol_service_write_slix_owned(&OWNER)
                        : is_save ? nfc_protocol_service_save_plus_owned(&OWNER)
                        : is_write
                            ? nfc_protocol_service_write_plus_owned(
                                  &OWNER, request->payload[0] == PLUS_WRITE_ENCRYPTED_SELECTOR)
                            : nfc_protocol_service_emulate_plus_owned(&OWNER, true);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot start NFC profile action: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = request->payload[0];
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }
    if (request->length > 0 && (request->payload[0] == TEXKOM_LOAD_SELECTOR ||
                                request->payload[0] == V_STORE_LOAD_SELECTOR)) {
      if (request->length != CARD_REQUEST_BYTES || request->capacity < sizeof(s_ticket))
        return SPI_STATUS_INVALID_ARG;
      nfc_store_info_t card = {0};
      memcpy(card.name, request->payload + CARD_NAME_OFFSET, sizeof(card.name));
      card.protocol = request->payload[CARD_PROTOCOL_OFFSET];
      card.uid_len = request->payload[CARD_UID_LENGTH_OFFSET];
      memcpy(card.uid, request->payload + CARD_UID_OFFSET, sizeof(card.uid));
      memcpy(card.atqa, request->payload + CARD_ATQA_OFFSET, sizeof(card.atqa));
      card.sak = request->payload[CARD_SAK_OFFSET];
      uint16_t payload_length;
      memcpy(&payload_length, request->payload + CARD_LENGTH_OFFSET, sizeof(payload_length));
      card.payload_len = payload_length;
      if (request->payload[CARD_INDEX_OFFSET] >= NFC_STORE_MAX_ENTRIES || card.uid_len == 0 ||
          card.uid_len > sizeof(card.uid) || memchr(card.name, 0, sizeof(card.name)) == NULL)
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      esp_err_t error = request->payload[0] == V_STORE_LOAD_SELECTOR
                            ? nfc_protocol_service_load_v_owned(
                                  &OWNER, request->payload[CARD_INDEX_OFFSET], &card)
                            : nfc_protocol_service_load_texkom_owned(
                                  &OWNER, request->payload[CARD_INDEX_OFFSET], &card);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot load saved NFC card: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = request->payload[0];
      s_has_session = true;
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }
    if (request->length > MATCHING_FILE_HEADER_BYTES &&
        request->payload[0] == MATCHING_FILE_SELECTOR) {
      uint8_t selector = request->payload[1];
      uint8_t index = selector == UL_LOAD_SELECTOR        ? 0
                      : selector == V_LOAD_SELECTOR       ? V_FILE_INDEX
                      : selector == CLASSIC_LOAD_SELECTOR ? CLASSIC_FILE_INDEX
                      : selector == PLUS_LOAD_SELECTOR    ? PLUS_FILE_INDEX
                                                          : FILE_OPERATION_COUNT;
      size_t name_length = request->length - MATCHING_FILE_HEADER_BYTES;
      if (index >= FILE_OPERATION_COUNT || name_length >= FILE_NAME_BYTES ||
          request->capacity < sizeof(s_ticket) ||
          memchr(request->payload + MATCHING_FILE_HEADER_BYTES, 0, name_length) != NULL)
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      nfc_store_info_t expected = {0};
      expected.protocol = request->payload[2];
      expected.uid_len = request->payload[3];
      memcpy(expected.uid, request->payload + MATCHING_FILE_UID_OFFSET, sizeof(expected.uid));
      char filename[FILE_NAME_BYTES];
      memcpy(filename, request->payload + MATCHING_FILE_HEADER_BYTES, name_length);
      filename[name_length] = 0;
      esp_err_t error = nfc_protocol_service_start_matching_file_owned(
          &OWNER, FILE_OPERATIONS[index], filename, &expected);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot load matching NFC profile: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = selector;
      s_has_session = true;
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }
    if (request->length > 0 && request->payload[0] >= FILE_OPERATION_BASE) {
      uint8_t index = request->payload[0] == PLUS_LOAD_SELECTOR      ? PLUS_FILE_INDEX
                      : request->payload[0] == CLASSIC_LOAD_SELECTOR ? CLASSIC_FILE_INDEX
                      : request->payload[0] == V_LOAD_SELECTOR
                          ? V_FILE_INDEX
                          : request->payload[0] - FILE_OPERATION_BASE;
      if ((request->payload[0] != PLUS_LOAD_SELECTOR &&
           request->payload[0] != CLASSIC_LOAD_SELECTOR && request->payload[0] != V_LOAD_SELECTOR &&
           index >= V_FILE_INDEX) ||
          index >= FILE_OPERATION_COUNT || request->length < FILE_REQUEST_MIN_BYTES ||
          request->length > FILE_NAME_BYTES || request->capacity < sizeof(s_ticket) ||
          memchr(request->payload + 1, 0, request->length - 1) != NULL)
        return SPI_STATUS_INVALID_ARG;
      if (host_rf_is_active() || host_nfc_mutation_is_active())
        return SPI_STATUS_BUSY;
      char filename[FILE_NAME_BYTES];
      memcpy(filename, request->payload + 1, request->length - 1);
      filename[request->length - 1] = '\0';
      esp_err_t error =
          nfc_protocol_service_start_file_owned(&OWNER, FILE_OPERATIONS[index], filename);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Cannot load NFC profile: %s", esp_err_to_name(error));
        led_signal_warning();
        return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
      }
      s_operation = request->payload[0];
      s_has_session = true;
      if (++s_ticket == 0)
        ++s_ticket;
      memcpy(request->out, &s_ticket, sizeof(s_ticket));
      request->out_length = sizeof(s_ticket);
      return SPI_STATUS_OK;
    }

    if ((request->length != 1 && request->length != KEY_REQUEST_BYTES &&
         request->length != SLIX_REQUEST_BYTES) ||
        request->payload[0] >= READ_OPERATION_COUNT || request->capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    if (host_rf_is_active() || host_nfc_mutation_is_active())
      return SPI_STATUS_BUSY;
    nfc_protocol_op_t operation = READ_OPERATIONS[request->payload[0]];
    bool can_authenticate = operation == NFC_PROTOCOL_OP_ULTRALIGHT ||
                            operation == NFC_PROTOCOL_OP_FELICA ||
                            operation == NFC_PROTOCOL_OP_PLUS;
    nfc_protocol_read_credentials_t credentials = {0};
    if (request->length == KEY_REQUEST_BYTES) {
      uint8_t flags = request->payload[1];
      if (!can_authenticate ||
          (flags != KEY_PRESENT_FLAG && flags != (KEY_PRESENT_FLAG | KEY_SECURE_FLAG)) ||
          ((flags & KEY_SECURE_FLAG) && operation != NFC_PROTOCOL_OP_ULTRALIGHT))
        return SPI_STATUS_INVALID_ARG;
      credentials.has_key = true;
      credentials.secure = (flags & KEY_SECURE_FLAG) != 0;
      memcpy(credentials.key, request->payload + KEY_OFFSET, sizeof(credentials.key));
    }
    if (request->length == SLIX_REQUEST_BYTES) {
      if (operation != NFC_PROTOCOL_OP_SLIX ||
          (request->payload[1] & ~NFC_PROTOCOL_SLIX_PASSWORD_MASK))
        return SPI_STATUS_INVALID_ARG;
      credentials.slix_mask = request->payload[1];
      memcpy(credentials.slix_passwords,
             request->payload + KEY_OFFSET,
             sizeof(credentials.slix_passwords));
    }
    esp_err_t error = (can_authenticate || operation == NFC_PROTOCOL_OP_SLIX)
                          ? nfc_protocol_service_start_read_owned(&OWNER, operation, &credentials)
                          : nfc_protocol_service_start_owned(&OWNER, operation);
    volatile uint8_t *secret = (volatile uint8_t *)&credentials;
    for (size_t index = 0; index < sizeof(credentials); index++)
      secret[index] = 0;
    if (error != ESP_OK) {
      if (error != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Cannot start protocol read: %s", esp_err_to_name(error));
        led_signal_warning();
      }
      return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    s_operation = request->payload[0];
    s_has_session = true;
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(request->out, &s_ticket, sizeof(s_ticket));
    request->out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_NFC_PROTOCOL_EMULATE ||
      request->command == SPI_ID_NFC_PROTOCOL_WRITE_T4T) {
    bool is_write = request->command == SPI_ID_NFC_PROTOCOL_WRITE_T4T;
    uint32_t ticket;
    if (request->length != sizeof(ticket) || request->capacity < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&ticket, request->payload, sizeof(ticket));
    bool is_read = s_operation < READ_OPERATION_COUNT && READ_EMULATE_SELECTORS[s_operation] != 0;
    bool is_file =
        s_operation == PLUS_LOAD_SELECTOR || s_operation == CLASSIC_LOAD_SELECTOR ||
        s_operation == V_LOAD_SELECTOR ||
        (s_operation >= FILE_OPERATION_BASE && s_operation < FILE_OPERATION_BASE + V_FILE_INDEX);
    if (!s_has_session || ticket == 0 || ticket != s_ticket ||
        (!is_read && !is_file && s_operation != TEXKOM_LOAD_SELECTOR &&
         s_operation != V_STORE_LOAD_SELECTOR) ||
        (is_write && s_operation != T4T_LOAD_SELECTOR))
      return SPI_STATUS_INVALID_ARG;
    if (host_rf_is_active() || host_nfc_mutation_is_active())
      return SPI_STATUS_BUSY;
    uint8_t next_operation;
    esp_err_t error;
    if (s_operation == V_STORE_LOAD_SELECTOR) {
      next_operation = SLIX_EMULATE_SELECTOR;
      error = nfc_protocol_service_emulate_v_saved_owned(&OWNER);
    } else if (s_operation == TEXKOM_LOAD_SELECTOR) {
      next_operation = TEXKOM_EMULATE_SELECTOR;
      error = nfc_protocol_service_emulate_texkom_owned(&OWNER);
    } else if (is_read) {
      next_operation = READ_EMULATE_SELECTORS[s_operation];
      nfc_protocol_op_t operation =
          next_operation == SLIX_EMULATE_SELECTOR ? NFC_PROTOCOL_OP_V_EMULATE
          : next_operation == TEXKOM_EMULATE_SELECTOR
              ? NFC_PROTOCOL_OP_TEXKOM_EMULATE
              : EMULATE_OPERATIONS[next_operation - EMULATE_OPERATION_BASE];
      error = nfc_protocol_service_emulate_read_owned(&OWNER, operation);
    } else {
      uint8_t index = s_operation == PLUS_LOAD_SELECTOR      ? PLUS_FILE_INDEX
                      : s_operation == CLASSIC_LOAD_SELECTOR ? CLASSIC_FILE_INDEX
                      : s_operation == V_LOAD_SELECTOR       ? V_FILE_INDEX
                                                             : s_operation - FILE_OPERATION_BASE;
      next_operation = is_write                      ? T4T_WRITE_SELECTOR
                       : index == PLUS_FILE_INDEX    ? PLUS_EMULATE_SELECTOR
                       : index == CLASSIC_FILE_INDEX ? CLASSIC_EMULATE_SELECTOR
                       : index == V_FILE_INDEX       ? SLIX_EMULATE_SELECTOR
                                                     : EMULATE_OPERATION_BASE + index;
      error = is_write ? nfc_protocol_service_write_t4t_owned(&OWNER)
                       : nfc_protocol_service_emulate_file_owned(&OWNER, EMULATE_OPERATIONS[index]);
    }
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Cannot start NFC profile action: %s", esp_err_to_name(error));
      led_signal_warning();
      return error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY : SPI_STATUS_ERROR;
    }
    s_operation = next_operation;
    if (++s_ticket == 0)
      ++s_ticket;
    memcpy(request->out, &s_ticket, sizeof(s_ticket));
    request->out_length = sizeof(s_ticket);
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_NFC_PROTOCOL_PAGE) {
    uint32_t ticket = 0;
    uint16_t page = 0;
    nfc_protocol_status_t status;
    if (request->length != PAGE_REQUEST_BYTES ||
        request->capacity < PAGE_HEADER_BYTES + PAGE_TEXT_BYTES)
      return SPI_STATUS_INVALID_ARG;
    memcpy(&ticket, request->payload, sizeof(ticket));
    memcpy(&page, request->payload + sizeof(ticket), sizeof(page));
    if (ticket == 0 || ticket != s_ticket ||
        nfc_protocol_service_status_owned(&OWNER, &status) != ESP_OK)
      return SPI_STATUS_INVALID_ARG;
    if (status.running || host_nfc_mutation_is_active() || host_rf_is_active())
      return SPI_STATUS_BUSY;
    const bool is_classic = status.operation == NFC_PROTOCOL_OP_CLASSIC_READ ||
                            status.operation == NFC_PROTOCOL_OP_CLASSIC_SAVE;
    if (status.state != NFC_PROTOCOL_STATE_DONE &&
        !(is_classic && (status.state == NFC_PROTOCOL_STATE_ERROR ||
                         status.state == NFC_PROTOCOL_STATE_CANCELLED)))
      return SPI_STATUS_INVALID_ARG;
    size_t pages = 0;
    char *text = (char *)request->out + PAGE_HEADER_BYTES;
    memset(request->out, 0, PAGE_HEADER_BYTES + PAGE_TEXT_BYTES);
    esp_err_t error;
    switch (status.operation) {
      case NFC_PROTOCOL_OP_CLASSIC_READ:
      case NFC_PROTOCOL_OP_CLASSIC_SAVE:
        error =
            nfc_protocol_service_classic_page_owned(&OWNER, page, text, PAGE_TEXT_BYTES, &pages);
        break;
      case NFC_PROTOCOL_OP_DESFIRE:
      case NFC_PROTOCOL_OP_DESFIRE_LOAD:
        error = nfc_protocol_service_desfire_page(page, text, PAGE_TEXT_BYTES, &pages);
        break;
      case NFC_PROTOCOL_OP_FELICA:
      case NFC_PROTOCOL_OP_FELICA_LOAD:
        error = nfc_protocol_service_felica_page(page, text, PAGE_TEXT_BYTES, &pages);
        break;
      case NFC_PROTOCOL_OP_NTAG4XX:
      case NFC_PROTOCOL_OP_NTAG4XX_LOAD:
        error = nfc_protocol_service_ntag4xx_page(page, text, PAGE_TEXT_BYTES, &pages);
        break;
      default:
        return SPI_STATUS_UNSUPPORTED;
    }
    if (error != ESP_OK)
      return SPI_STATUS_ERROR;
    if (pages == 0 || pages > UINT16_MAX || page >= pages)
      return SPI_STATUS_INVALID_ARG;
    uint16_t count = (uint16_t)pages;
    memcpy(request->out, &ticket, sizeof(ticket));
    memcpy(request->out + sizeof(ticket), &page, sizeof(page));
    memcpy(request->out + PAGE_REQUEST_BYTES, &count, sizeof(count));
    text[PAGE_TEXT_BYTES - 1] = '\0';
    request->out_length = PAGE_HEADER_BYTES + strlen(text) + 1;
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_NFC_PROTOCOL_STATUS &&
      request->command != SPI_ID_NFC_PROTOCOL_STOP)
    return SPI_STATUS_UNSUPPORTED;
  const bool session_stop = request->command == SPI_ID_NFC_PROTOCOL_STOP && request->length == 0;
  if (!session_stop) {
    uint32_t ticket = 0;
    if (request->length != sizeof(ticket))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&ticket, request->payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
  }
  if (request->capacity < STATUS_BYTES)
    return SPI_STATUS_INVALID_ARG;
  if (request->command == SPI_ID_NFC_PROTOCOL_STOP)
    host_nfc_protocol_stop();
  nfc_protocol_status_t status;
  if (nfc_protocol_service_status_owned(&OWNER, &status) != ESP_OK) {
    if (!session_stop)
      return SPI_STATUS_INVALID_ARG;
    memset(request->out, 0, STATUS_BYTES);
    request->out_length = STATUS_BYTES;
    return SPI_STATUS_OK;
  }
  memset(request->out, 0, STATUS_BYTES);
  memcpy(request->out, &s_ticket, sizeof(s_ticket));
  request->out[STATUS_RUNNING_OFFSET] = status.running;
  request->out[STATUS_STATE_OFFSET] = status.state;
  request->out[STATUS_OPERATION_OFFSET] = s_operation;
  request->out[STATUS_LINES_OFFSET] =
      status.result.line_count > STATUS_LINE_COUNT ? STATUS_LINE_COUNT : status.result.line_count;
  int32_t error = status.error;
  memcpy(request->out + STATUS_ERROR_OFFSET, &error, sizeof(error));
  memcpy(request->out + STATUS_HEADER_BYTES,
         status.result.heading,
         strnlen(status.result.heading, STATUS_HEADING_BYTES - 1));
  for (size_t index = 0; index < request->out[STATUS_LINES_OFFSET]; ++index)
    memcpy(request->out + STATUS_HEADER_BYTES + STATUS_HEADING_BYTES + index * STATUS_LINE_BYTES,
           status.result.lines[index],
           strnlen(status.result.lines[index], STATUS_LINE_BYTES - 1));
  request->out_length = STATUS_BYTES;
  return SPI_STATUS_OK;
}
