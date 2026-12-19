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

#define crypto_scalarmult_BYTES 32U
#define crypto_scalarmult_SCALARBYTES 32U

static inline int sodium_init(void) { return -1; }

static inline void sodium_memzero(void *pnt, size_t len) {
    volatile unsigned char *p = (volatile unsigned char *)pnt;
    while (len--) {
        *p++ = 0;
    }
}

static inline int crypto_sign_seed_keypair(unsigned char *pk, unsigned char *sk, const unsigned char *seed) {
    (void)pk; (void)sk; (void)seed;
    return -1;
}

static inline int crypto_sign_detached(unsigned char *sig, unsigned long long *siglen_p,
                                       const unsigned char *m, unsigned long long mlen,
                                       const unsigned char *sk) {
    (void)sig; (void)m; (void)mlen; (void)sk;
    if (siglen_p) *siglen_p = 0;
    return -1;
}

static inline int crypto_sign_ed25519_pk_to_curve25519(unsigned char *curve25519_pk,
                                                       const unsigned char *ed25519_pk) {
    (void)curve25519_pk; (void)ed25519_pk;
    return -1;
}

static inline int crypto_sign_ed25519_sk_to_curve25519(unsigned char *curve25519_sk,
                                                       const unsigned char *ed25519_sk) {
    (void)curve25519_sk; (void)ed25519_sk;
    return -1;
}

static inline int crypto_scalarmult(unsigned char *q, const unsigned char *n, const unsigned char *p) {
    (void)q; (void)n; (void)p;
    return -1;
}

static inline int crypto_sign_verify_detached(const unsigned char *sig, const unsigned char *m,
                                              unsigned long long mlen, const unsigned char *pk) {
    (void)sig; (void)m; (void)mlen; (void)pk;
    return -1;
}
