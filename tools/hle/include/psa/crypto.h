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

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t psa_status_t;
typedef uint32_t psa_algorithm_t;

#define PSA_SUCCESS ((psa_status_t)0)
#define PSA_ERROR_NOT_SUPPORTED ((psa_status_t)-134)

#define PSA_ALG_SHA_256 ((psa_algorithm_t)0x02000009)
#define PSA_ALG_HMAC(hash_alg) ((psa_algorithm_t)(0x03800000 | ((hash_alg) & 0xff)))
#define PSA_ALG_CMAC ((psa_algorithm_t)0x03c00200)
#define PSA_ALG_CTR ((psa_algorithm_t)0x04c01000)
#define PSA_ALG_ECB_NO_PADDING ((psa_algorithm_t)0x04404400)
#define PSA_ALG_CBC_NO_PADDING ((psa_algorithm_t)0x04404000)
#define PSA_ALG_CCM ((psa_algorithm_t)0x05500100)
#define PSA_ALG_AEAD_WITH_SHORTENED_TAG(aead_alg, tag_length) \
    ((psa_algorithm_t)(((aead_alg) & ~0x003f0000) | (((tag_length) & 0x3f) << 16)))

typedef struct {
    psa_algorithm_t alg;
} psa_hash_operation_t;

#define PSA_HASH_OPERATION_INIT {0}

static inline psa_status_t psa_hash_setup(psa_hash_operation_t *operation, psa_algorithm_t alg) {
    (void)operation; (void)alg;
    return PSA_ERROR_NOT_SUPPORTED;
}
static inline psa_status_t psa_hash_update(psa_hash_operation_t *operation, const uint8_t *input,
                                           size_t input_length) {
    (void)operation; (void)input; (void)input_length;
    return PSA_ERROR_NOT_SUPPORTED;
}
static inline psa_status_t psa_hash_finish(psa_hash_operation_t *operation, uint8_t *hash,
                                           size_t hash_size, size_t *hash_length) {
    (void)operation; (void)hash; (void)hash_size;
    if (hash_length) *hash_length = 0;
    return PSA_ERROR_NOT_SUPPORTED;
}
static inline psa_status_t psa_hash_abort(psa_hash_operation_t *operation) {
    (void)operation;
    return PSA_SUCCESS;
}

#ifdef __cplusplus
}
#endif
