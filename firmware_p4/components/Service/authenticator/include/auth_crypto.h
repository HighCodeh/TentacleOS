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

#ifndef AUTH_CRYPTO_H
#define AUTH_CRYPTO_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "psa/crypto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUTH_CRYPTO_KEY_SIZE       32U
#define AUTH_CRYPTO_DIGEST_MAX     64U
#define AUTH_CRYPTO_SALT_SIZE      16U
#define AUTH_CRYPTO_KDF_ITERATIONS 210000U
#define AUTH_CRYPTO_KDF_BATCH      64U

typedef struct {
  const uint8_t *data;
  size_t size;
} auth_crypto_span_t;

typedef struct {
  auth_crypto_span_t key;
  psa_algorithm_t hash;
} auth_crypto_mac_t;

typedef esp_err_t (*auth_crypto_progress_cb_t)(void *context);

typedef struct {
  auth_crypto_progress_cb_t checkpoint;
  void *context;
} auth_crypto_progress_t;

esp_err_t auth_crypto_mac(const auth_crypto_mac_t *params,
                          auth_crypto_span_t input,
                          uint8_t out_digest[AUTH_CRYPTO_DIGEST_MAX],
                          size_t *out_size);
esp_err_t auth_crypto_derive(auth_crypto_span_t password,
                             const uint8_t salt[AUTH_CRYPTO_SALT_SIZE],
                             uint8_t out_key[AUTH_CRYPTO_KEY_SIZE]);
esp_err_t auth_crypto_derive_with_progress(auth_crypto_span_t password,
                                           const uint8_t salt[AUTH_CRYPTO_SALT_SIZE],
                                           const auth_crypto_progress_t *progress,
                                           uint8_t out_key[AUTH_CRYPTO_KEY_SIZE]);
void auth_crypto_wipe(void *data, size_t size);

#ifdef __cplusplus
}
#endif
#endif
