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

#include "auth_fido.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "psa/crypto.h"

#include "auth_crypto.h"
#include "ctap.h"
#include "sha256.h"

#define ECC_BYTES            32U
#define ECC_PUBLIC_BYTES     65U
#define ECC_SIGNATURE_BYTES  64U
#define ECC_BITS             256U
#define ECC_UNCOMPRESSED     4U
#define AES_BLOCK_BYTES      16U
#define CBC_MAX_BYTES        256U
#define BYTE_BITS            8U
#define PIN_MIN_LENGTH       4U
#define PIN_MAX_LENGTH       63U
#define CREDENTIAL_FLAG_MASK 255U
#define CREDENTIAL_USER_MAX  64U

struct auth_fido {
  ctap_state_t state;
  auth_vault_t *vault;
  auth_fido_hooks_t hooks;
  bool is_faulted;
};

static const char *TAG = "AUTH_FIDO";
static auth_fido_t *s_active;

static ctap_crypto_status_t crypto_init(const ctap_crypto_t *crypto, uint32_t seed);
static ctap_crypto_status_t random_bytes(const ctap_crypto_t *crypto, uint8_t *out, size_t size);
static ctap_crypto_status_t
public_key(const ctap_crypto_t *crypto, const uint8_t *private_key, uint8_t *out);
static ctap_crypto_status_t sign_hash(const ctap_crypto_t *crypto,
                                      const uint8_t *private_key,
                                      const uint8_t *hash,
                                      size_t size,
                                      uint8_t *out,
                                      const uint8_t *fixed_k);
static ctap_crypto_status_t shared_secret(const ctap_crypto_t *crypto,
                                          const uint8_t *public_key,
                                          const uint8_t *private_key,
                                          uint8_t *out);
static ctap_crypto_status_t encrypt_cbc(
    const ctap_crypto_t *crypto, const uint8_t *iv, const uint8_t *key, uint8_t *data, size_t size);
static ctap_crypto_status_t decrypt_cbc(
    const ctap_crypto_t *crypto, const uint8_t *iv, const uint8_t *key, uint8_t *data, size_t size);
static ctap_crypto_status_t bind_hash(const ctap_crypto_t *crypto, void *context);
static ctap_crypto_status_t
digest(const ctap_crypto_t *crypto, const uint8_t *data, size_t size, uint8_t *out);
static ctap_storage_status_t storage_init(const ctap_storage_t *storage);
static ctap_storage_status_t storage_find(const ctap_storage_t *storage, ctap_storage_item_t *item);
static ctap_storage_status_t storage_write(const ctap_storage_t *storage,
                                           ctap_storage_item_t *item);
static ctap_storage_status_t storage_delete(const ctap_storage_t *storage, uint32_t id);
static ctap_storage_status_t
storage_counter(const ctap_storage_t *storage, uint32_t increment, uint32_t *out);
static size_t storage_remaining(const ctap_storage_t *storage, const ctap_storage_item_t *item);
static ctap_storage_status_t storage_erase(const ctap_storage_t *storage);
static ctap_crypto_status_t checked_crypto(psa_status_t status);
static ctap_storage_status_t checked_storage(esp_err_t result);
static psa_status_t import_private(const uint8_t *bytes,
                                   psa_algorithm_t algorithm,
                                   psa_key_usage_t usage,
                                   psa_key_id_t *out);
static ctap_crypto_status_t
cipher(const uint8_t *iv, const uint8_t *key, uint8_t *data, size_t size, bool is_encrypt);
static bool valid_item(const auth_vault_item_t *item);

static const ctap_crypto_t CRYPTO = {.init = crypto_init,
                                     .rng_init = crypto_init,
                                     .rng_generate_data = random_bytes,
                                     .ecc_secp256r1_compute_public_key = public_key,
                                     .ecc_secp256r1_sign = sign_hash,
                                     .ecc_secp256r1_shared_secret = shared_secret,
                                     .aes_256_cbc_encrypt = encrypt_cbc,
                                     .aes_256_cbc_decrypt = decrypt_cbc,
                                     .sha256_bind_ctx = bind_hash,
                                     .sha256_compute_digest = digest,
                                     .sha256 = &hash_alg_sha256};
static const ctap_storage_t STORAGE = {.init = storage_init,
                                       .find_item = storage_find,
                                       .create_or_update_item = storage_write,
                                       .delete_item = storage_delete,
                                       .increment_counter = storage_counter,
                                       .estimate_num_remaining_items = storage_remaining,
                                       .erase = storage_erase};
static const ctap_state_t INITIAL_STATE = CTAP_STATE_CONST_INIT(&CRYPTO, &STORAGE);

esp_err_t
auth_fido_open(auth_vault_t *vault, const auth_fido_hooks_t *hooks, auth_fido_t **out_fido) {
  if (out_fido == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_fido = NULL;
  if (vault == NULL || hooks == NULL || hooks->presence == NULL || hooks->now == NULL ||
      hooks->keepalive == NULL)
    return ESP_ERR_INVALID_ARG;
  if (s_active != NULL)
    return ESP_ERR_INVALID_STATE;
  auth_fido_t *fido = heap_caps_calloc(1, sizeof(*fido), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (fido == NULL) {
    ESP_LOGE(TAG, "Cannot allocate CTAP context");
    return ESP_ERR_NO_MEM;
  }
  memcpy(&fido->state, &INITIAL_STATE, sizeof(INITIAL_STATE));
  fido->vault = vault;
  fido->hooks = *hooks;
  s_active = fido;
  if (storage_init(&STORAGE) == CTAP_STORAGE_OK && crypto_init(&CRYPTO, 0) == CTAP_CRYPTO_OK)
    ctap_init(&fido->state);
  if (fido->is_faulted) {
    auth_fido_close(fido);
    return ESP_FAIL;
  }
  *out_fido = fido;
  return ESP_OK;
}

void auth_fido_close(auth_fido_t *fido) {
  if (fido == NULL || fido != s_active)
    return;
  s_active = NULL;
  auth_crypto_wipe(fido, sizeof(*fido));
  free(fido);
}

esp_err_t auth_fido_request(auth_fido_t *fido,
                            const uint8_t *request,
                            size_t request_size,
                            uint8_t *out_response,
                            size_t capacity,
                            size_t *out_size) {
  if (out_size != NULL)
    *out_size = 0;
  if (fido == NULL || fido != s_active || request == NULL || request_size == 0 ||
      request_size > AUTH_FIDO_MESSAGE_MAX || out_response == NULL ||
      capacity < AUTH_FIDO_MESSAGE_MAX + 1 || out_size == NULL)
    return ESP_ERR_INVALID_ARG;
  if (fido->is_faulted)
    return ESP_ERR_INVALID_STATE;
  ctap_response_t response = {.data = out_response + 1, .data_max_size = AUTH_FIDO_MESSAGE_MAX};
  out_response[0] =
      ctap_request(&fido->state, request[0], request_size - 1, request + 1, &response);
  if (fido->is_faulted || response.length > AUTH_FIDO_MESSAGE_MAX) {
    auth_crypto_wipe(out_response, capacity);
    ESP_LOGE(TAG, "CTAP backend failed; session must close");
    return ESP_FAIL;
  }
  *out_size = out_response[0] == CTAP2_OK ? response.length + 1 : 1;
  return ESP_OK;
}

uint32_t ctap_get_current_time(void) {
  return s_active == NULL ? 0 : s_active->hooks.now(s_active->hooks.context);
}
void ctap_send_keepalive_if_needed(ctap_keepalive_status_t status) {
  if (s_active != NULL)
    s_active->hooks.keepalive(s_active->hooks.context, (uint8_t)status);
}
ctap_user_presence_result_t ctap_wait_for_user_presence(void) {
  if (s_active == NULL || s_active->is_faulted)
    return CTAP_UP_RESULT_DENY;
  switch (s_active->hooks.presence(s_active->hooks.context)) {
    case AUTH_FIDO_ALLOW:
      return CTAP_UP_RESULT_ALLOW;
    case AUTH_FIDO_CANCEL:
      return CTAP_UP_RESULT_CANCEL;
    case AUTH_FIDO_TIMEOUT:
      return CTAP_UP_RESULT_TIMEOUT;
    default:
      return CTAP_UP_RESULT_DENY;
  }
}

static ctap_crypto_status_t checked_crypto(psa_status_t status) {
  if (status == PSA_SUCCESS)
    return CTAP_CRYPTO_OK;
  if (s_active != NULL)
    s_active->is_faulted = true;
  return CTAP_CRYPTO_ERROR;
}
static ctap_crypto_status_t crypto_init(const ctap_crypto_t *crypto, uint32_t seed) {
  (void)crypto;
  (void)seed;
  return checked_crypto(psa_crypto_init());
}
static ctap_crypto_status_t random_bytes(const ctap_crypto_t *crypto, uint8_t *out, size_t size) {
  (void)crypto;
  psa_status_t status = psa_generate_random(out, size);
  if (status != PSA_SUCCESS)
    auth_crypto_wipe(out, size);
  return checked_crypto(status);
}
static psa_status_t import_private(const uint8_t *bytes,
                                   psa_algorithm_t algorithm,
                                   psa_key_usage_t usage,
                                   psa_key_id_t *out) {
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
  psa_set_key_bits(&attributes, ECC_BITS);
  psa_set_key_algorithm(&attributes, algorithm);
  psa_set_key_usage_flags(&attributes, usage);
  psa_status_t status = psa_import_key(&attributes, bytes, ECC_BYTES, out);
  psa_reset_key_attributes(&attributes);
  return status;
}
static ctap_crypto_status_t
public_key(const ctap_crypto_t *crypto, const uint8_t *private_key, uint8_t *out) {
  (void)crypto;
  psa_key_id_t id = 0;
  uint8_t public_bytes[ECC_PUBLIC_BYTES] = {0};
  size_t size = 0;
  psa_status_t status =
      import_private(private_key, PSA_ALG_ECDSA(PSA_ALG_SHA_256), PSA_KEY_USAGE_SIGN_HASH, &id);
  if (status == PSA_SUCCESS)
    status = psa_export_public_key(id, public_bytes, sizeof(public_bytes), &size);
  psa_status_t cleanup = psa_destroy_key(id);
  if (status == PSA_SUCCESS)
    status = cleanup;
  if (status == PSA_SUCCESS && size == sizeof(public_bytes) && public_bytes[0] == ECC_UNCOMPRESSED)
    memcpy(out, public_bytes + 1, sizeof(public_bytes) - 1);
  else {
    memset(out, 0, ECC_PUBLIC_BYTES - 1);
    status = PSA_ERROR_GENERIC_ERROR;
  }
  return checked_crypto(status);
}
static ctap_crypto_status_t sign_hash(const ctap_crypto_t *crypto,
                                      const uint8_t *private_key,
                                      const uint8_t *hash,
                                      size_t size,
                                      uint8_t *out,
                                      const uint8_t *fixed_k) {
  (void)crypto;
  if (fixed_k != NULL || size != ECC_BYTES)
    return checked_crypto(PSA_ERROR_INVALID_ARGUMENT);
  psa_key_id_t id = 0;
  size_t written = 0;
  psa_status_t status =
      import_private(private_key, PSA_ALG_ECDSA(PSA_ALG_SHA_256), PSA_KEY_USAGE_SIGN_HASH, &id);
  if (status == PSA_SUCCESS)
    status = psa_sign_hash(
        id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), hash, size, out, ECC_SIGNATURE_BYTES, &written);
  psa_status_t cleanup = psa_destroy_key(id);
  if (status == PSA_SUCCESS)
    status = cleanup;
  if (status != PSA_SUCCESS || written != ECC_SIGNATURE_BYTES) {
    memset(out, 0, ECC_SIGNATURE_BYTES);
    status = PSA_ERROR_GENERIC_ERROR;
  }
  return checked_crypto(status);
}
static ctap_crypto_status_t shared_secret(const ctap_crypto_t *crypto,
                                          const uint8_t *public_bytes,
                                          const uint8_t *private_key,
                                          uint8_t *out) {
  (void)crypto;
  uint8_t peer[ECC_PUBLIC_BYTES] = {ECC_UNCOMPRESSED};
  memcpy(peer + 1, public_bytes, ECC_PUBLIC_BYTES - 1);
  psa_key_id_t id = 0;
  size_t written = 0;
  psa_status_t status = import_private(private_key, PSA_ALG_ECDH, PSA_KEY_USAGE_DERIVE, &id);
  if (status == PSA_SUCCESS)
    status = psa_raw_key_agreement(PSA_ALG_ECDH, id, peer, sizeof(peer), out, ECC_BYTES, &written);
  psa_status_t cleanup = psa_destroy_key(id);
  if (status == PSA_SUCCESS)
    status = cleanup;
  if (status != PSA_SUCCESS || written != ECC_BYTES) {
    memset(out, 0, ECC_BYTES);
    status = PSA_ERROR_GENERIC_ERROR;
  }
  return checked_crypto(status);
}
static ctap_crypto_status_t
cipher(const uint8_t *iv, const uint8_t *key, uint8_t *data, size_t size, bool is_encrypt) {
  if (size == 0 || size > CBC_MAX_BYTES || size % AES_BLOCK_BYTES != 0)
    return checked_crypto(PSA_ERROR_INVALID_ARGUMENT);
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
  psa_set_key_algorithm(&attributes, PSA_ALG_CBC_NO_PADDING);
  psa_set_key_usage_flags(&attributes, is_encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
  psa_key_id_t id = 0;
  psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
  uint8_t output[CBC_MAX_BYTES + AES_BLOCK_BYTES] = {0};
  size_t first = 0, last = 0;
  psa_status_t status = psa_import_key(&attributes, key, AUTH_CRYPTO_KEY_SIZE, &id);
  if (status == PSA_SUCCESS)
    status = is_encrypt ? psa_cipher_encrypt_setup(&operation, id, PSA_ALG_CBC_NO_PADDING)
                        : psa_cipher_decrypt_setup(&operation, id, PSA_ALG_CBC_NO_PADDING);
  if (status == PSA_SUCCESS)
    status = psa_cipher_set_iv(&operation, iv, AES_BLOCK_BYTES);
  if (status == PSA_SUCCESS)
    status = psa_cipher_update(&operation, data, size, output, sizeof(output), &first);
  if (status == PSA_SUCCESS)
    status = psa_cipher_finish(&operation, output + first, sizeof(output) - first, &last);
  psa_status_t aborted = psa_cipher_abort(&operation), destroyed = psa_destroy_key(id);
  psa_reset_key_attributes(&attributes);
  if (status == PSA_SUCCESS)
    status = aborted != PSA_SUCCESS ? aborted : destroyed;
  if (status == PSA_SUCCESS && first + last == size)
    memcpy(data, output, size);
  else {
    auth_crypto_wipe(data, size);
    status = PSA_ERROR_GENERIC_ERROR;
  }
  auth_crypto_wipe(output, sizeof(output));
  return checked_crypto(status);
}
static ctap_crypto_status_t encrypt_cbc(const ctap_crypto_t *crypto,
                                        const uint8_t *iv,
                                        const uint8_t *key,
                                        uint8_t *data,
                                        size_t size) {
  (void)crypto;
  return cipher(iv, key, data, size, true);
}
static ctap_crypto_status_t decrypt_cbc(const ctap_crypto_t *crypto,
                                        const uint8_t *iv,
                                        const uint8_t *key,
                                        uint8_t *data,
                                        size_t size) {
  (void)crypto;
  return cipher(iv, key, data, size, false);
}
static ctap_crypto_status_t bind_hash(const ctap_crypto_t *crypto, void *context) {
  (void)crypto;
  (void)context;
  return CTAP_CRYPTO_OK;
}
static ctap_crypto_status_t
digest(const ctap_crypto_t *crypto, const uint8_t *data, size_t size, uint8_t *out) {
  (void)crypto;
  size_t written = 0;
  psa_status_t status = psa_hash_compute(PSA_ALG_SHA_256, data, size, out, ECC_BYTES, &written);
  if (status != PSA_SUCCESS || written != ECC_BYTES) {
    memset(out, 0, ECC_BYTES);
    status = PSA_ERROR_GENERIC_ERROR;
  }
  return checked_crypto(status);
}

static bool valid_item(const auth_vault_item_t *item) {
  if (item->kind == AUTH_VAULT_KIND_FIDO_COUNTER)
    return item->size == sizeof(uint32_t);
  if (item->kind == AUTH_VAULT_KIND_FIDO_PIN) {
    if (item->size != sizeof(ctap_pin_persistent_state_t))
      return false;
    const ctap_pin_persistent_state_t *pin = (const void *)item->data;
    return pin->pin_total_remaining_attempts <= CTAP_PIN_TOTAL_ATTEMPTS && pin->is_pin_set <= 1 &&
           pin->pin_min_code_point_length >= PIN_MIN_LENGTH &&
           pin->pin_min_code_point_length <= PIN_MAX_LENGTH &&
           (!pin->is_pin_set || (pin->pin_code_point_length >= pin->pin_min_code_point_length &&
                                 pin->pin_code_point_length <= PIN_MAX_LENGTH));
  }
  if (item->kind != AUTH_VAULT_KIND_FIDO_CREDENTIAL ||
      item->size < sizeof(ctap_credential_source_t))
    return false;
  const ctap_credential_source_t *record = (const void *)item->data;
  return (record->flags & ~CREDENTIAL_FLAG_MASK) == 0 && record->user_id_offset != 0 &&
         record->user_id_offset <= record->user_name_offset &&
         (size_t)(record->user_name_offset - record->user_id_offset) <= CREDENTIAL_USER_MAX &&
         record->user_name_offset <= record->user_display_name_offset &&
         record->user_display_name_offset <= record->variable_data_end_offset &&
         sizeof(*record) + record->variable_data_end_offset == item->size;
}
static ctap_storage_status_t checked_storage(esp_err_t result) {
  if (result == ESP_OK)
    return CTAP_STORAGE_OK;
  if (result == ESP_ERR_NOT_FOUND)
    return CTAP_STORAGE_ITEM_NOT_FOUND;
  if (s_active != NULL)
    s_active->is_faulted = true;
  return result == ESP_ERR_NO_MEM ? CTAP_STORAGE_OUT_OF_MEMORY_ERROR : CTAP_STORAGE_ERROR;
}
static ctap_storage_status_t storage_init(const ctap_storage_t *storage) {
  (void)storage;
  auth_vault_item_t item = {0};
  unsigned pins = 0, counters = 0;
  esp_err_t result;
  while ((result = auth_vault_find(s_active->vault, &item)) == ESP_OK) {
    if (item.kind != AUTH_VAULT_KIND_OTP && !valid_item(&item))
      return checked_storage(ESP_FAIL);
    pins += item.kind == AUTH_VAULT_KIND_FIDO_PIN;
    counters += item.kind == AUTH_VAULT_KIND_FIDO_COUNTER;
    if (pins > 1 || counters > 1)
      return checked_storage(ESP_FAIL);
    item.kind = 0;
  }
  return checked_storage(result == ESP_ERR_NOT_FOUND ? ESP_OK : result);
}
static ctap_storage_status_t storage_find(const ctap_storage_t *storage,
                                          ctap_storage_item_t *item) {
  (void)storage;
  auth_vault_item_t found = {.id = item->handle, .kind = item->key};
  esp_err_t result;
  do {
    result = auth_vault_find(s_active->vault, &found);
    if (result != ESP_OK)
      return checked_storage(result);
    if (found.kind == AUTH_VAULT_KIND_OTP)
      found.kind = item->key;
    else
      break;
  } while (true);
  if (!valid_item(&found))
    return checked_storage(ESP_FAIL);
  *item = (ctap_storage_item_t){
      .handle = found.id, .key = found.kind, .size = found.size, .data = found.data};
  return CTAP_STORAGE_OK;
}
static ctap_storage_status_t storage_write(const ctap_storage_t *storage,
                                           ctap_storage_item_t *item) {
  (void)storage;
  auth_vault_item_t value = {
      .id = item->handle, .kind = item->key, .size = item->size, .data = item->data};
  if (!valid_item(&value))
    return checked_storage(ESP_ERR_INVALID_ARG);
  esp_err_t result = auth_vault_write(s_active->vault, &value);
  if (result == ESP_OK) {
    item->handle = value.id;
    item->data = value.data;
  }
  return checked_storage(result);
}
static ctap_storage_status_t storage_delete(const ctap_storage_t *storage, uint32_t id) {
  (void)storage;
  auth_vault_item_t item = {.id = id == 0 ? AUTH_VAULT_RECORD_COUNT : id - 1};
  esp_err_t result = auth_vault_find(s_active->vault, &item);
  if (result == ESP_OK && (item.id != id || item.kind == AUTH_VAULT_KIND_OTP))
    result = ESP_ERR_INVALID_ARG;
  if (result == ESP_OK)
    result = auth_vault_delete(s_active->vault, id);
  return checked_storage(result);
}
static ctap_storage_status_t
storage_counter(const ctap_storage_t *storage, uint32_t increment, uint32_t *out) {
  (void)storage;
  auth_vault_item_t item = {.kind = AUTH_VAULT_KIND_FIDO_COUNTER};
  esp_err_t result = auth_vault_find(s_active->vault, &item);
  if (result != ESP_OK && result != ESP_ERR_NOT_FOUND)
    return checked_storage(result);
  uint32_t counter = 0;
  if (result == ESP_OK) {
    if (!valid_item(&item))
      return checked_storage(ESP_FAIL);
    for (size_t i = 0; i < sizeof(counter); ++i)
      counter |= (uint32_t)item.data[i] << (BYTE_BITS * i);
  }
  if (increment > UINT32_MAX - counter)
    return checked_storage(ESP_ERR_INVALID_STATE);
  counter += increment;
  uint8_t bytes[sizeof(counter)];
  for (size_t i = 0; i < sizeof(counter); ++i)
    bytes[i] = (uint8_t)(counter >> (BYTE_BITS * i));
  item.data = bytes;
  item.size = sizeof(bytes);
  result = auth_vault_write(s_active->vault, &item);
  if (result == ESP_OK)
    *out = counter;
  return checked_storage(result);
}
static size_t storage_remaining(const ctap_storage_t *storage, const ctap_storage_item_t *item) {
  (void)storage;
  (void)item;
  size_t free_records = auth_vault_remaining(s_active->vault);
  return free_records > 2 ? free_records - 2 : 0;
}
static ctap_storage_status_t storage_erase(const ctap_storage_t *storage) {
  (void)storage;
  return checked_storage(auth_vault_clear_fido(s_active->vault));
}
