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

#include "subghz_keys.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "psa/crypto.h"
#else
#include <openssl/aes.h>
#endif

#include "subghz_workspace.h"

#define AES_BLOCK_BYTES 16U
#define BYTE_BITS       8U

static const char *TAG __attribute__((unused)) = "SUBGHZ_KEYS";

subghz_keys_t *subghz_keys_alloc(void) {
  subghz_keys_t *store = subghz_workspace_alloc(sizeof(*store));
  store->mfname = "";
  return store;
}

bool subghz_keys_load(subghz_keys_t *store, const char *path) {
  FILE *file = fopen(path, "r");
  if (!file)
    return false;
  char line[SUBGHZ_KEYS_LINE_SIZE];
  char maker[SUBGHZ_KEYS_LINE_SIZE] = {0};
  uint64_t pending_key = 0;
  bool has_key = false;
  bool valid = true;
  size_t initial_count = store->count;
  while (fgets(line, sizeof(line), file)) {
    uint64_t key = 0;
    unsigned long type = 0;
    char *name = NULL;
    char *end = NULL;
    if (strncmp(line, "Manufacturer:", strlen("Manufacturer:")) == 0) {
      const char *value = line + strlen("Manufacturer:");
      while (*value == ' ')
        ++value;
      snprintf(maker, sizeof(maker), "%s", value);
      maker[strcspn(maker, "\r\n")] = 0;
      has_key = false;
      continue;
    }
    if (strncmp(line, "Key (Hex):", strlen("Key (Hex):")) == 0) {
      errno = 0;
      const char *value = line + strlen("Key (Hex):");
      pending_key = strtoull(value, &end, 16);
      has_key = errno == 0 && end != value;
      continue;
    }
    if (strncmp(line, "Type:", strlen("Type:")) == 0 && has_key && maker[0]) {
      errno = 0;
      type = strtoul(line + strlen("Type:"), &end, 10);
      if (errno || type > UINT16_MAX) {
        valid = false;
        break;
      }
      key = pending_key;
      name = maker;
      has_key = false;
    } else if (isxdigit((unsigned char)line[0])) {
      errno = 0;
      key = strtoull(line, &end, 16);
      if (errno || end - line != 16 || *end != ':')
        continue;
      type = strtoul(end + 1, &end, 10);
      if (*end != ':' || type > UINT16_MAX) {
        valid = false;
        break;
      }
      name = end + 1;
      name[strcspn(name, "\r\n")] = 0;
    } else {
      continue;
    }
    if (name == NULL || !name[0] || store->count == SUBGHZ_KEYS_CAPACITY) {
      valid = false;
      break;
    }
    subghz_key_t *entry = &store->items[store->count++];
    entry->key = key;
    entry->type = (uint16_t)type;
    memcpy(entry->name, name, strlen(name) + 1);
  }
  if (ferror(file))
    valid = false;
  if (fclose(file) != 0)
    valid = false;
  if (!valid)
    store->count = initial_count;
  return valid && store->count > initial_count;
}

bool subghz_keys_raw_get_data(const char *path, size_t offset, uint8_t *data, size_t count) {
  if (!path || offset > LONG_MAX)
    return false;
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  char header[9] = {0};
  bool ok = fread(header, 1, 8, file) == 8 && memcmp(header, "Filetype", 8) != 0;
  ok = ok && fseek(file, (long)offset, SEEK_SET) == 0 && fread(data, 1, count, file) == count;
  if (fclose(file) != 0)
    ok = false;
  return ok;
}

static bool aes_block(const uint8_t *key, const uint8_t *in, uint8_t *out, bool encrypt) {
#ifdef ESP_PLATFORM
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
  psa_set_key_bits(&attributes, AES_BLOCK_BYTES * BYTE_BITS);
  psa_set_key_usage_flags(&attributes, encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&attributes, PSA_ALG_ECB_NO_PADDING);
  psa_status_t status = psa_crypto_init();
  if (status == PSA_SUCCESS)
    status = psa_import_key(&attributes, key, AES_BLOCK_BYTES, &id);
  size_t written = 0;
  if (status == PSA_SUCCESS) {
    status =
        encrypt
            ? psa_cipher_encrypt(
                  id, PSA_ALG_ECB_NO_PADDING, in, AES_BLOCK_BYTES, out, AES_BLOCK_BYTES, &written)
            : psa_cipher_decrypt(
                  id, PSA_ALG_ECB_NO_PADDING, in, AES_BLOCK_BYTES, out, AES_BLOCK_BYTES, &written);
    psa_destroy_key(id);
  }
  psa_reset_key_attributes(&attributes);
  return status == PSA_SUCCESS && written == AES_BLOCK_BYTES;
#else
  AES_KEY context;
  if (encrypt) {
    if (AES_set_encrypt_key(key, AES_BLOCK_BYTES * BYTE_BITS, &context) != 0)
      return false;
    AES_encrypt(in, out, &context);
  } else {
    if (AES_set_decrypt_key(key, AES_BLOCK_BYTES * BYTE_BITS, &context) != 0)
      return false;
    AES_decrypt(in, out, &context);
  }
  return true;
#endif
}

bool subghz_keys_aes128_ecb_encrypt(const uint8_t *key, const uint8_t *in, uint8_t *out) {
  return aes_block(key, in, out, true);
}

bool subghz_keys_aes128_ecb_decrypt(const uint8_t *key, const uint8_t *in, uint8_t *out) {
  return aes_block(key, in, out, false);
}
