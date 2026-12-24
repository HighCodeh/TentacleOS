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

// Key record fields adapted from RogueMaster / Flipper Zero contributors (GPLv3).
// Upstream 4670a4cbe84a, lib/subghz/subghz_keystore.h and subghz_keystore_i.h.
// Modified for TentacleOS on 2026-12-23. See docs/SubGhz/codecs.md#credits and codecs/LICENSE.

#ifndef SUBGHZ_KEYS_H
#define SUBGHZ_KEYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SUBGHZ_KEYS_LINE_SIZE 256U
#define SUBGHZ_KEYS_CAPACITY  512U

typedef struct {
  char name[SUBGHZ_KEYS_LINE_SIZE];
  uint64_t key;
  uint16_t type;
} subghz_key_t;

typedef struct {
  subghz_key_t items[SUBGHZ_KEYS_CAPACITY];
  size_t count;
  const char *mfname;
  uint8_t kl_type;
} subghz_keys_t;

subghz_keys_t *subghz_keys_alloc(void);
bool subghz_keys_load(subghz_keys_t *store, const char *path);
bool subghz_keys_raw_get_data(const char *path, size_t offset, uint8_t *data, size_t count);
bool subghz_keys_aes128_ecb_encrypt(const uint8_t *key, const uint8_t *in, uint8_t *out);
bool subghz_keys_aes128_ecb_decrypt(const uint8_t *key, const uint8_t *in, uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif
