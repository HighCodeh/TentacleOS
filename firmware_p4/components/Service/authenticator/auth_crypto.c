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
  if (password.data == NULL || password.size == 0 || salt == NULL || out_key == NULL)
    return ESP_ERR_INVALID_ARG;
  psa_key_derivation_operation_t operation = PSA_KEY_DERIVATION_OPERATION_INIT;
  psa_status_t status = psa_key_derivation_setup(&operation, PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256));
  if (status == PSA_SUCCESS)
    status = psa_key_derivation_input_integer(
        &operation, PSA_KEY_DERIVATION_INPUT_COST, AUTH_CRYPTO_KDF_ITERATIONS);
  if (status == PSA_SUCCESS)
    status = psa_key_derivation_input_bytes(
        &operation, PSA_KEY_DERIVATION_INPUT_SALT, salt, AUTH_CRYPTO_SALT_SIZE);
  if (status == PSA_SUCCESS)
    status = psa_key_derivation_input_bytes(
        &operation, PSA_KEY_DERIVATION_INPUT_PASSWORD, password.data, password.size);
  if (status == PSA_SUCCESS)
    status = psa_key_derivation_output_bytes(&operation, out_key, AUTH_CRYPTO_KEY_SIZE);
  psa_status_t cleanup = psa_key_derivation_abort(&operation);
  if (status == PSA_SUCCESS)
    status = cleanup;
  if (status != PSA_SUCCESS) {
    ESP_LOGE(TAG, "Vault key derivation failed: %ld", (long)status);
    auth_crypto_wipe(out_key, AUTH_CRYPTO_KEY_SIZE);
    return ESP_FAIL;
  }
  return ESP_OK;
}
