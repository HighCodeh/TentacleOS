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

#include "auth_accounts.h"

#include <string.h>

#include "esp_log.h"

#include "auth_crypto.h"

#define RECORD_VERSION 1U
#define RECORD_SIZE    214U
#define OFFSET_PERIOD  8U
#define OFFSET_COUNTER 12U
#define OFFSET_LABEL   20U
#define OFFSET_ISSUER  85U
#define OFFSET_SECRET  150U
#define BYTE_BITS      8U

static const char *TAG = "AUTH_ACCOUNTS";

static void encode(const auth_otp_account_t *account, uint8_t *out);
static esp_err_t decode(const auth_vault_item_t *item, auth_otp_account_t *out);
static esp_err_t find(auth_vault_t *vault, uint32_t id, auth_vault_item_t *out);

esp_err_t auth_accounts_add(auth_vault_t *vault, const char *uri, uint32_t *out_id) {
  if (out_id == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_id = 0;
  auth_otp_account_t account = {0};
  uint8_t record[RECORD_SIZE] = {0};
  esp_err_t result = auth_otp_parse_uri(uri, &account);
  if (result == ESP_OK) {
    encode(&account, record);
    auth_vault_item_t item = {.kind = AUTH_VAULT_KIND_OTP, .size = sizeof(record), .data = record};
    result = auth_vault_write(vault, &item);
    if (result == ESP_OK)
      *out_id = item.id;
  }
  auth_crypto_wipe(&account, sizeof(account));
  auth_crypto_wipe(record, sizeof(record));
  return result;
}

esp_err_t
auth_accounts_next(auth_vault_t *vault, uint32_t after, auth_accounts_entry_t *out_entry) {
  if (out_entry == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_entry, 0, sizeof(*out_entry));
  auth_vault_item_t item = {.id = after, .kind = AUTH_VAULT_KIND_OTP};
  auth_otp_account_t account = {0};
  esp_err_t result = auth_vault_find(vault, &item);
  if (result == ESP_OK)
    result = decode(&item, &account);
  if (result == ESP_OK) {
    out_entry->id = item.id;
    memcpy(out_entry->label, account.label, sizeof(out_entry->label));
    memcpy(out_entry->issuer, account.issuer, sizeof(out_entry->issuer));
    out_entry->type = account.type;
    out_entry->digits = account.digits;
    out_entry->period = account.period;
  }
  auth_crypto_wipe(&account, sizeof(account));
  return result;
}

esp_err_t
auth_accounts_previous(auth_vault_t *vault, uint32_t before, auth_accounts_entry_t *out_entry) {
  if (out_entry == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_entry, 0, sizeof(*out_entry));
  if (before > AUTH_VAULT_RECORD_COUNT)
    return ESP_ERR_INVALID_ARG;
  auth_vault_item_t item = {.kind = AUTH_VAULT_KIND_OTP};
  uint32_t previous = 0;
  for (uint32_t index = 0; index < AUTH_VAULT_RECORD_COUNT; ++index) {
    esp_err_t result = auth_vault_find(vault, &item);
    if (result == ESP_ERR_NOT_FOUND)
      break;
    if (result != ESP_OK)
      return result;
    if (before != 0 && item.id >= before)
      break;
    previous = item.id;
  }
  if (previous == 0)
    return ESP_ERR_NOT_FOUND;
  return auth_accounts_next(vault, previous - 1, out_entry);
}

esp_err_t auth_accounts_code(auth_vault_t *vault,
                             uint32_t id,
                             uint64_t utc_seconds,
                             bool is_time_synced,
                             bool is_advance_hotp,
                             char out_code[AUTH_OTP_CODE_SIZE],
                             uint32_t *out_remaining) {
  if (out_code == NULL || out_remaining == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_code, 0, AUTH_OTP_CODE_SIZE);
  *out_remaining = 0;
  auth_vault_item_t item = {0};
  auth_otp_account_t account = {0};
  uint8_t record[RECORD_SIZE] = {0};
  esp_err_t result = find(vault, id, &item);
  if (result == ESP_OK)
    result = decode(&item, &account);
  if (result != ESP_OK)
    goto cleanup;
  if (account.type == AUTH_OTP_TOTP) {
    if (!is_time_synced || is_advance_hotp) {
      result = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    result = auth_otp_code(&account, utc_seconds / account.period, out_code);
    if (result == ESP_OK)
      *out_remaining = account.period - (uint32_t)(utc_seconds % account.period);
  } else {
    if (!is_advance_hotp || account.counter == UINT64_MAX) {
      result = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    result = auth_otp_code(&account, account.counter, out_code);
    if (result != ESP_OK)
      goto cleanup;
    ++account.counter;
    encode(&account, record);
    item.data = record;
    item.size = sizeof(record);
    result = auth_vault_write(vault, &item);
  }
cleanup:
  auth_crypto_wipe(&account, sizeof(account));
  auth_crypto_wipe(record, sizeof(record));
  if (result != ESP_OK) {
    auth_crypto_wipe(out_code, AUTH_OTP_CODE_SIZE);
    *out_remaining = 0;
    ESP_LOGW(TAG, "Code unavailable: %ld", (long)result);
  }
  return result;
}

esp_err_t auth_accounts_delete(auth_vault_t *vault, uint32_t id) {
  auth_vault_item_t item = {0};
  esp_err_t result = find(vault, id, &item);
  return result == ESP_OK ? auth_vault_delete(vault, id) : result;
}

static esp_err_t find(auth_vault_t *vault, uint32_t id, auth_vault_item_t *out) {
  if (id == 0 || id > AUTH_VAULT_RECORD_COUNT)
    return ESP_ERR_INVALID_ARG;
  *out = (auth_vault_item_t){.id = id - 1, .kind = AUTH_VAULT_KIND_OTP};
  esp_err_t result = auth_vault_find(vault, out);
  return result == ESP_OK && out->id != id ? ESP_ERR_NOT_FOUND : result;
}

static void encode(const auth_otp_account_t *account, uint8_t *out) {
  memset(out, 0, RECORD_SIZE);
  out[0] = RECORD_VERSION;
  out[1] = account->type;
  out[2] = account->hash;
  out[3] = account->digits;
  out[4] = account->secret_size;
  for (size_t i = 0; i < sizeof(account->period); ++i)
    out[OFFSET_PERIOD + i] = (uint8_t)(account->period >> (BYTE_BITS * i));
  for (size_t i = 0; i < sizeof(account->counter); ++i)
    out[OFFSET_COUNTER + i] = (uint8_t)(account->counter >> (BYTE_BITS * i));
  memcpy(out + OFFSET_LABEL, account->label, sizeof(account->label));
  memcpy(out + OFFSET_ISSUER, account->issuer, sizeof(account->issuer));
  memcpy(out + OFFSET_SECRET, account->secret, sizeof(account->secret));
}

static esp_err_t decode(const auth_vault_item_t *item, auth_otp_account_t *out) {
  if (item->size != RECORD_SIZE || item->data[0] != RECORD_VERSION || item->data[5] != 0 ||
      item->data[6] != 0 || item->data[7] != 0)
    return ESP_ERR_INVALID_VERSION;
  memset(out, 0, sizeof(*out));
  const uint8_t *data = item->data;
  out->type = data[1];
  out->hash = data[2];
  out->digits = data[3];
  out->secret_size = data[4];
  for (size_t i = 0; i < sizeof(out->period); ++i)
    out->period |= (uint32_t)data[OFFSET_PERIOD + i] << (BYTE_BITS * i);
  for (size_t i = 0; i < sizeof(out->counter); ++i)
    out->counter |= (uint64_t)data[OFFSET_COUNTER + i] << (BYTE_BITS * i);
  memcpy(out->label, data + OFFSET_LABEL, sizeof(out->label));
  memcpy(out->issuer, data + OFFSET_ISSUER, sizeof(out->issuer));
  memcpy(out->secret, data + OFFSET_SECRET, sizeof(out->secret));
  return auth_otp_validate(out);
}
