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

#include "auth_crypto.h"

#include <string.h>

#include "esp_log.h"

#define KDF_COUNTER_SIZE 4U

_Static_assert(AUTH_CRYPTO_KEY_SIZE == PSA_HASH_LENGTH(PSA_ALG_SHA_256),
               "Vault PBKDF2 derives exactly one SHA-256 block");

static const char *TAG = "AUTH_CRYPTO";

void auth_crypto_wipe(void *data, size_t size) {
  volatile uint8_t *bytes = data;
  while (size-- != 0)
    *bytes++ = 0;
}

esp_err_t auth_crypto_mac(const auth_crypto_mac_t *params,
                          auth_crypto_span_t input,
                          uint8_t out_digest[AUTH_CRYPTO_DIGEST_MAX],
                          size_t *out_size) {
  if (out_size != NULL)
    *out_size = 0;
  if (params == NULL || out_digest == NULL || out_size == NULL || params->key.data == NULL ||
      params->key.size == 0 || (input.size != 0 && input.data == NULL) ||
      (params->hash != PSA_ALG_SHA_1 && params->hash != PSA_ALG_SHA_256 &&
       params->hash != PSA_ALG_SHA_512))
    return ESP_ERR_INVALID_ARG;
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_key_id_t key = 0;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
  psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(params->hash));
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_status_t status = psa_import_key(&attributes, params->key.data, params->key.size, &key);
  if (status == PSA_SUCCESS)
    status = psa_mac_compute(key,
                             PSA_ALG_HMAC(params->hash),
                             input.data,
                             input.size,
                             out_digest,
                             AUTH_CRYPTO_DIGEST_MAX,
                             out_size);
  psa_status_t cleanup = psa_destroy_key(key);
  psa_reset_key_attributes(&attributes);
  if (status == PSA_SUCCESS)
    status = cleanup;
  if (status != PSA_SUCCESS || *out_size != PSA_HASH_LENGTH(params->hash)) {
    ESP_LOGE(TAG, "HMAC failed: %ld", (long)status);
    auth_crypto_wipe(out_digest, AUTH_CRYPTO_DIGEST_MAX);
    *out_size = 0;
    return ESP_FAIL;
  }
  return ESP_OK;
}

esp_err_t auth_crypto_derive(auth_crypto_span_t password,
                             const uint8_t salt[AUTH_CRYPTO_SALT_SIZE],
                             uint8_t out_key[AUTH_CRYPTO_KEY_SIZE]) {
  return auth_crypto_derive_with_progress(password, salt, NULL, out_key);
}

esp_err_t auth_crypto_derive_with_progress(auth_crypto_span_t password,
                                           const uint8_t salt[AUTH_CRYPTO_SALT_SIZE],
                                           const auth_crypto_progress_t *progress,
                                           uint8_t out_key[AUTH_CRYPTO_KEY_SIZE]) {
  if (password.data == NULL || password.size == 0 || salt == NULL || out_key == NULL)
    return ESP_ERR_INVALID_ARG;
  if (progress != NULL && progress->checkpoint == NULL)
    return ESP_ERR_INVALID_ARG;
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_key_id_t key = 0;
  psa_status_t status = PSA_SUCCESS;
  psa_status_t released = PSA_SUCCESS;
  esp_err_t result = ESP_OK;
  uint8_t input[AUTH_CRYPTO_SALT_SIZE + KDF_COUNTER_SIZE] = {0};
  uint8_t previous[AUTH_CRYPTO_KEY_SIZE] = {0};
  uint8_t digest[AUTH_CRYPTO_KEY_SIZE] = {0};
  size_t written = 0;
  memset(out_key, 0, AUTH_CRYPTO_KEY_SIZE);
  if (progress != NULL) {
    result = progress->checkpoint(progress->context);
    if (result != ESP_OK)
      goto cleanup;
  }
  psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
  psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
  status = psa_import_key(&attributes, password.data, password.size, &key);
  if (status != PSA_SUCCESS)
    goto cleanup;
  memcpy(input, salt, AUTH_CRYPTO_SALT_SIZE);
  input[sizeof(input) - 1] = 1;
  // The SDK's monolithic PBKDF2 call cannot yield or observe cancellation.
  for (uint32_t iteration = 0; iteration < AUTH_CRYPTO_KDF_ITERATIONS; ++iteration) {
    status = psa_mac_compute(key,
                             PSA_ALG_HMAC(PSA_ALG_SHA_256),
                             iteration == 0 ? input : previous,
                             iteration == 0 ? sizeof(input) : sizeof(previous),
                             digest,
                             sizeof(digest),
                             &written);
    if (status != PSA_SUCCESS || written != sizeof(digest)) {
      if (status == PSA_SUCCESS)
        status = PSA_ERROR_CORRUPTION_DETECTED;
      goto cleanup;
    }
    for (size_t index = 0; index < AUTH_CRYPTO_KEY_SIZE; ++index)
      out_key[index] ^= digest[index];
    memcpy(previous, digest, sizeof(previous));
    if (progress != NULL && ((iteration + 1) % AUTH_CRYPTO_KDF_BATCH == 0 ||
                             iteration + 1 == AUTH_CRYPTO_KDF_ITERATIONS)) {
      result = progress->checkpoint(progress->context);
      if (result != ESP_OK)
        goto cleanup;
    }
  }
cleanup:
  released = psa_destroy_key(key);
  psa_reset_key_attributes(&attributes);
  auth_crypto_wipe(input, sizeof(input));
  auth_crypto_wipe(previous, sizeof(previous));
  auth_crypto_wipe(digest, sizeof(digest));
  if (status == PSA_SUCCESS)
    status = released;
  if (status != PSA_SUCCESS) {
    ESP_LOGE(TAG, "Vault key derivation failed: %ld", (long)status);
    result = ESP_FAIL;
  }
  if (result != ESP_OK)
    auth_crypto_wipe(out_key, AUTH_CRYPTO_KEY_SIZE);
  return result;
}
