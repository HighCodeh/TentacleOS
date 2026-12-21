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

#include "auth_vault.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "psa/crypto.h"

#include "auth_crypto.h"
#include "storage_atomic.h"
#include "vfs_sdcard.h"

#define VAULT_VERSION            1U
#define VAULT_HEADER_SIZE        64U
#define VAULT_TAG_SIZE           16U
#define VAULT_NONCE_SIZE         12U
#define VAULT_RECORD_HEADER      12U
#define VAULT_RECORD_SIZE        (VAULT_RECORD_HEADER + AUTH_VAULT_DATA_MAX)
#define VAULT_BODY_SIZE          (AUTH_VAULT_RECORD_COUNT * VAULT_RECORD_SIZE)
#define VAULT_FILE_SIZE          (VAULT_HEADER_SIZE + VAULT_BODY_SIZE + VAULT_TAG_SIZE)
#define VAULT_VERSION_OFFSET     8U
#define VAULT_GENERATION_OFFSET  12U
#define VAULT_SIZE_OFFSET        20U
#define VAULT_SALT_OFFSET        24U
#define VAULT_NONCE_OFFSET       40U
#define VAULT_KDF_OFFSET         52U
#define VAULT_BYTE_BITS          8U
#define VAULT_SLOT_COUNT         2U
#define VAULT_KIND_OFFSET        4U
#define VAULT_DATA_SIZE_OFFSET   8U
#define VAULT_STAGE_DIRECTORY    AUTH_VAULT_DIRECTORY ".next"
#define VAULT_PREVIOUS_DIRECTORY AUTH_VAULT_DIRECTORY ".previous"
#define VAULT_DELETED_DIRECTORY  AUTH_VAULT_DIRECTORY ".deleted"
#define VAULT_PATH_SIZE (sizeof(AUTH_VAULT_BACKUP_DIRECTORY) + AUTH_VAULT_BACKUP_NAME_MAX + 16U)

static const char *TAG = "AUTH_VAULT";
static const uint8_t MAGIC[VAULT_VERSION_OFFSET] = {'H', 'B', 'A', 'U', 'T', 'H', 0, 0};
static const char *const PATHS[] = {AUTH_VAULT_DIRECTORY "/vault0.bin",
                                    AUTH_VAULT_DIRECTORY "/vault1.bin",
                                    AUTH_VAULT_DIRECTORY "/vault0.bin.tmp",
                                    AUTH_VAULT_DIRECTORY "/vault1.bin.tmp"};
#define VAULT_PATH_COUNT (sizeof(PATHS) / sizeof(PATHS[0]))

struct auth_vault {
  uint64_t generation;
  uint8_t salt[AUTH_CRYPTO_SALT_SIZE];
  uint8_t key[AUTH_CRYPTO_KEY_SIZE];
  bool is_faulted;
  _Alignas(uint32_t) uint8_t records[VAULT_BODY_SIZE];
};

static uint64_t read_le(const uint8_t *bytes, size_t size);
static void write_le(uint8_t *bytes, uint64_t value, size_t size);
static esp_err_t read_file(const char *path, uint8_t *buffer);
static esp_err_t crypt_file(auth_vault_t *vault, uint8_t *buffer, bool is_encrypt);
static bool valid_header(const uint8_t *buffer);
static bool valid_records(const uint8_t *records);
static bool valid_kind(uint32_t kind);
static esp_err_t save(auth_vault_t *vault);
static esp_err_t write_snapshot(auth_vault_t *vault, const char *path, uint64_t generation);
static esp_err_t exists(const char *path, bool *out_exists);
static esp_err_t remove_directory(const char *path);
static esp_err_t recover_directories(void);

esp_err_t auth_vault_open(const char *password, bool is_create, auth_vault_t **out_vault) {
  return auth_vault_open_with_progress(password, is_create, NULL, out_vault);
}

esp_err_t auth_vault_probe(bool *out_present) {
  if (out_present == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_present = false;
  if (!vfs_sdcard_try_acquire())
    return ESP_ERR_INVALID_STATE;
  esp_err_t result = ESP_ERR_INVALID_STATE;
  bool has_file = false;
  if (!vfs_sdcard_is_mounted())
    goto cleanup;
  for (size_t index = 0; index < VAULT_PATH_COUNT; ++index) {
    struct stat info;
    if (stat(PATHS[index], &info) == 0)
      has_file = true;
    else if (errno != ENOENT) {
      result = ESP_FAIL;
      goto cleanup;
    }
  }
  const char *transactions[] = {
      VAULT_STAGE_DIRECTORY, VAULT_PREVIOUS_DIRECTORY, VAULT_DELETED_DIRECTORY};
  for (size_t index = 0; index < sizeof(transactions) / sizeof(transactions[0]); ++index) {
    bool present = false;
    result = exists(transactions[index], &present);
    if (result != ESP_OK)
      goto cleanup;
    has_file |= present;
  }
  *out_present = has_file;
  result = ESP_OK;
cleanup:
  vfs_sdcard_release();
  return result;
}

esp_err_t auth_vault_open_with_progress(const char *password,
                                        bool is_create,
                                        const auth_crypto_progress_t *progress,
                                        auth_vault_t **out_vault) {
  if (out_vault == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_vault = NULL;
  if (password == NULL)
    return ESP_ERR_INVALID_ARG;
  if (progress != NULL && progress->checkpoint == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t password_size = strnlen(password, AUTH_VAULT_PASSWORD_MAX + 1);
  if (password_size < AUTH_VAULT_PASSWORD_MIN || password_size > AUTH_VAULT_PASSWORD_MAX)
    return ESP_ERR_INVALID_ARG;
  auth_vault_t *vault = NULL;
  uint8_t selected_key[AUTH_CRYPTO_KEY_SIZE] = {0};
  uint8_t *buffer = NULL;
  esp_err_t result = ESP_ERR_INVALID_STATE;
  if (!vfs_sdcard_try_acquire())
    return result;
  if (!vfs_sdcard_is_mounted())
    goto cleanup;
  result = recover_directories();
  if (result != ESP_OK)
    goto cleanup;
  vault = heap_caps_calloc(1, sizeof(*vault), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  buffer = heap_caps_malloc(VAULT_FILE_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (vault == NULL || buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate vault buffers");
    result = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  bool has_file = false, has_valid = false;
  uint64_t selected_generation = 0;
  for (size_t index = 0; index < VAULT_PATH_COUNT; ++index) {
    result = read_file(PATHS[index], buffer);
    if (result == ESP_ERR_NOT_FOUND)
      continue;
    has_file = true;
    if (is_create) {
      result = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    if (result != ESP_OK || !valid_header(buffer)) {
      if (index >= VAULT_SLOT_COUNT &&
          (result == ESP_ERR_INVALID_SIZE || (result == ESP_OK && !valid_header(buffer))))
        continue;
      result = result == ESP_OK ? ESP_ERR_INVALID_VERSION : result;
      goto cleanup;
    }
    result = auth_crypto_derive_with_progress(
        (auth_crypto_span_t){(const uint8_t *)password, password_size},
        buffer + VAULT_SALT_OFFSET,
        progress,
        vault->key);
    if (result != ESP_OK)
      goto cleanup;
    result = crypt_file(vault, buffer, false);
    if (result != ESP_OK || !valid_records(buffer + VAULT_HEADER_SIZE)) {
      if (index >= VAULT_SLOT_COUNT)
        continue;
      result = ESP_FAIL;
      goto cleanup;
    }
    uint64_t generation = read_le(buffer + VAULT_GENERATION_OFFSET, sizeof(generation));
    if (has_valid && memcmp(vault->salt, buffer + VAULT_SALT_OFFSET, sizeof(vault->salt)) != 0) {
      result = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    if (has_valid && generation == selected_generation &&
        memcmp(vault->records, buffer + VAULT_HEADER_SIZE, sizeof(vault->records)) != 0) {
      result = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    if (!has_valid || generation > selected_generation) {
      memcpy(vault->records, buffer + VAULT_HEADER_SIZE, sizeof(vault->records));
      memcpy(vault->salt, buffer + VAULT_SALT_OFFSET, sizeof(vault->salt));
      memcpy(selected_key, vault->key, sizeof(selected_key));
      selected_generation = generation;
      has_valid = true;
    }
  }
  vault->generation = selected_generation;
  if (has_valid)
    memcpy(vault->key, selected_key, sizeof(selected_key));
  if (is_create && !has_file) {
    if (mkdir(AUTH_VAULT_DIRECTORY, 0700) != 0 && errno != EEXIST) {
      result = ESP_FAIL;
      goto cleanup;
    }
    if (psa_generate_random(vault->salt, sizeof(vault->salt)) != PSA_SUCCESS) {
      result = ESP_FAIL;
      goto cleanup;
    }
    result = auth_crypto_derive_with_progress(
        (auth_crypto_span_t){(const uint8_t *)password, password_size},
        vault->salt,
        progress,
        vault->key);
    if (result == ESP_OK)
      result = save(vault);
    if (result != ESP_OK)
      goto cleanup;
  } else if (!has_valid) {
    result = ESP_ERR_NOT_FOUND;
    goto cleanup;
  }
  result = remove_directory(VAULT_PREVIOUS_DIRECTORY);
  if (result == ESP_OK)
    result = remove_directory(VAULT_STAGE_DIRECTORY);
  if (result != ESP_OK)
    goto cleanup;
  *out_vault = vault;
  vault = NULL;
  result = ESP_OK;
cleanup:
  auth_crypto_wipe(selected_key, sizeof(selected_key));
  if (buffer != NULL) {
    auth_crypto_wipe(buffer, VAULT_FILE_SIZE);
    free(buffer);
  }
  if (vault != NULL) {
    auth_crypto_wipe(vault, sizeof(*vault));
    free(vault);
  }
  if (*out_vault == NULL)
    vfs_sdcard_release();
  return result;
}

void auth_vault_close(auth_vault_t *vault) {
  if (vault == NULL)
    return;
  auth_crypto_wipe(vault, sizeof(*vault));
  free(vault);
  vfs_sdcard_release();
}

esp_err_t auth_vault_find(auth_vault_t *vault, auth_vault_item_t *item) {
  if (vault == NULL || item == NULL || item->id > AUTH_VAULT_RECORD_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (vault->is_faulted)
    return ESP_ERR_INVALID_STATE;
  for (uint32_t index = item->id; index < AUTH_VAULT_RECORD_COUNT; ++index) {
    uint8_t *record = vault->records + index * VAULT_RECORD_SIZE;
    uint32_t kind = (uint32_t)read_le(record + VAULT_KIND_OFFSET, sizeof(kind));
    if (kind == 0 || (item->kind != 0 && item->kind != kind))
      continue;
    *item = (auth_vault_item_t){
        .id = index + 1,
        .kind = kind,
        .size = (size_t)read_le(record + VAULT_DATA_SIZE_OFFSET, sizeof(uint32_t)),
        .data = record + VAULT_RECORD_HEADER};
    return ESP_OK;
  }
  return ESP_ERR_NOT_FOUND;
}

esp_err_t auth_vault_write(auth_vault_t *vault, auth_vault_item_t *item) {
  if (vault == NULL || item == NULL || item->id > AUTH_VAULT_RECORD_COUNT ||
      !valid_kind(item->kind) || item->data == NULL || item->size == 0 ||
      item->size > AUTH_VAULT_DATA_MAX)
    return ESP_ERR_INVALID_ARG;
  if (vault->is_faulted)
    return ESP_ERR_INVALID_STATE;
  uint32_t id = item->id;
  if (id == 0) {
    for (uint32_t index = 0; index < AUTH_VAULT_RECORD_COUNT; ++index)
      if (read_le(vault->records + index * VAULT_RECORD_SIZE + VAULT_KIND_OFFSET,
                  sizeof(uint32_t)) == 0) {
        id = index + 1;
        break;
      }
    if (id == 0)
      return ESP_ERR_NO_MEM;
  }
  uint8_t *record = vault->records + (id - 1) * VAULT_RECORD_SIZE;
  if (item->id != 0 && read_le(record + VAULT_KIND_OFFSET, sizeof(uint32_t)) != item->kind)
    return ESP_ERR_INVALID_ARG;
  memmove(record + VAULT_RECORD_HEADER, item->data, item->size);
  memset(record + VAULT_RECORD_HEADER + item->size, 0, AUTH_VAULT_DATA_MAX - item->size);
  write_le(record, id, sizeof(id));
  write_le(record + VAULT_KIND_OFFSET, item->kind, sizeof(item->kind));
  write_le(record + VAULT_DATA_SIZE_OFFSET, item->size, sizeof(uint32_t));
  esp_err_t result = save(vault);
  if (result == ESP_OK) {
    item->id = id;
    item->data = record + VAULT_RECORD_HEADER;
  }
  return result;
}

esp_err_t auth_vault_delete(auth_vault_t *vault, uint32_t id) {
  if (vault == NULL || id == 0 || id > AUTH_VAULT_RECORD_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (vault->is_faulted)
    return ESP_ERR_INVALID_STATE;
  uint8_t *record = vault->records + (id - 1) * VAULT_RECORD_SIZE;
  if (read_le(record + VAULT_KIND_OFFSET, sizeof(uint32_t)) == 0)
    return ESP_ERR_NOT_FOUND;
  auth_crypto_wipe(record, VAULT_RECORD_SIZE);
  return save(vault);
}

esp_err_t auth_vault_clear_fido(auth_vault_t *vault) {
  if (vault == NULL || vault->is_faulted)
    return ESP_ERR_INVALID_STATE;
  for (size_t index = 0; index < AUTH_VAULT_RECORD_COUNT; ++index) {
    uint8_t *record = vault->records + index * VAULT_RECORD_SIZE;
    uint32_t kind = (uint32_t)read_le(record + VAULT_KIND_OFFSET, sizeof(kind));
    if (kind != AUTH_VAULT_KIND_OTP)
      auth_crypto_wipe(record, VAULT_RECORD_SIZE);
  }
  return save(vault);
}

size_t auth_vault_remaining(const auth_vault_t *vault) {
  if (vault == NULL || vault->is_faulted)
    return 0;
  size_t count = 0;
  for (size_t index = 0; index < AUTH_VAULT_RECORD_COUNT; ++index)
    if (read_le(vault->records + index * VAULT_RECORD_SIZE + VAULT_KIND_OFFSET, sizeof(uint32_t)) ==
        0)
      ++count;
  return count;
}

esp_err_t auth_vault_change_password(auth_vault_t *vault,
                                     const char *password,
                                     const auth_crypto_progress_t *progress) {
  if (vault == NULL || password == NULL || (progress != NULL && progress->checkpoint == NULL))
    return ESP_ERR_INVALID_ARG;
  size_t size = strnlen(password, AUTH_VAULT_PASSWORD_MAX + 1);
  if (size < AUTH_VAULT_PASSWORD_MIN || size > AUTH_VAULT_PASSWORD_MAX)
    return ESP_ERR_INVALID_ARG;
  if (vault->is_faulted || vault->generation == UINT64_MAX)
    return ESP_ERR_INVALID_STATE;
  auth_vault_t *replacement =
      heap_caps_malloc(sizeof(*replacement), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (replacement == NULL) {
    ESP_LOGE(TAG, "Cannot allocate password replacement");
    return ESP_ERR_NO_MEM;
  }
  memcpy(replacement, vault, sizeof(*replacement));
  esp_err_t result = ESP_FAIL;
  if (psa_generate_random(replacement->salt, sizeof(replacement->salt)) != PSA_SUCCESS)
    goto cleanup;
  result = auth_crypto_derive_with_progress((auth_crypto_span_t){(const uint8_t *)password, size},
                                            replacement->salt,
                                            progress,
                                            replacement->key);
  if (result != ESP_OK)
    goto cleanup;
  result = remove_directory(VAULT_STAGE_DIRECTORY);
  if (result != ESP_OK)
    goto cleanup;
  if (mkdir(VAULT_STAGE_DIRECTORY, 0700) != 0) {
    result = ESP_FAIL;
    goto cleanup;
  }
  uint64_t generation = vault->generation + 1;
  result = write_snapshot(replacement, VAULT_STAGE_DIRECTORY "/vault0.bin", generation);
  if (result != ESP_OK)
    goto cleanup;
  if (progress != NULL && (result = progress->checkpoint(progress->context)) != ESP_OK)
    goto cleanup;
  // No cancellation between the two renames: recovery keeps either complete directory.
  bool previous = false;
  result = exists(VAULT_PREVIOUS_DIRECTORY, &previous);
  if (result != ESP_OK || previous) {
    result = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  vault->is_faulted = true;
  if (rename(AUTH_VAULT_DIRECTORY, VAULT_PREVIOUS_DIRECTORY) != 0 ||
      rename(VAULT_STAGE_DIRECTORY, AUTH_VAULT_DIRECTORY) != 0) {
    result = ESP_FAIL;
    goto cleanup;
  }
  result = remove_directory(VAULT_PREVIOUS_DIRECTORY);
  if (result == ESP_OK) {
    replacement->generation = generation;
    memcpy(vault, replacement, sizeof(*vault));
  }
cleanup:
  auth_crypto_wipe(replacement, sizeof(*replacement));
  free(replacement);
  return result;
}

esp_err_t auth_vault_backup(auth_vault_t *vault, const char *name) {
  if (vault == NULL || name == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t size = strnlen(name, AUTH_VAULT_BACKUP_NAME_MAX + 1);
  if (size == 0 || size > AUTH_VAULT_BACKUP_NAME_MAX)
    return ESP_ERR_INVALID_ARG;
  for (size_t index = 0; index < size; ++index) {
    char c = name[index];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
          c == '_'))
      return ESP_ERR_INVALID_ARG;
  }
  if (vault->is_faulted)
    return ESP_ERR_INVALID_STATE;
  if (mkdir(AUTH_VAULT_BACKUP_DIRECTORY, 0700) != 0 && errno != EEXIST)
    return ESP_FAIL;
  char path[VAULT_PATH_SIZE], temporary[VAULT_PATH_SIZE];
  snprintf(path, sizeof(path), "%s/%s.bin", AUTH_VAULT_BACKUP_DIRECTORY, name);
  snprintf(temporary, sizeof(temporary), "%s/%s.bin.tmp", AUTH_VAULT_BACKUP_DIRECTORY, name);
  bool present = false;
  esp_err_t result = exists(path, &present);
  if (result != ESP_OK || present)
    return result == ESP_OK ? ESP_ERR_INVALID_STATE : result;
  result = exists(temporary, &present);
  if (result != ESP_OK || present)
    return result == ESP_OK ? ESP_ERR_INVALID_STATE : result;
  return write_snapshot(vault, path, vault->generation);
}

esp_err_t auth_vault_erase(auth_vault_t *vault) {
  if (vault == NULL)
    return ESP_ERR_INVALID_ARG;
  bool deleted = false, active = false;
  esp_err_t result = exists(VAULT_DELETED_DIRECTORY, &deleted);
  if (result == ESP_OK)
    result = exists(AUTH_VAULT_DIRECTORY, &active);
  if (result != ESP_OK || (deleted && active))
    return result == ESP_OK ? ESP_ERR_INVALID_STATE : result;
  if (!deleted) {
    if (vault->is_faulted)
      return ESP_ERR_INVALID_STATE;
    if (rename(AUTH_VAULT_DIRECTORY, VAULT_DELETED_DIRECTORY) != 0)
      return ESP_FAIL;
  }
  vault->is_faulted = true;
  auth_crypto_wipe(vault->records, sizeof(vault->records));
  result = remove_directory(VAULT_PREVIOUS_DIRECTORY);
  if (result == ESP_OK)
    result = remove_directory(VAULT_STAGE_DIRECTORY);
  if (result == ESP_OK)
    result = remove_directory(VAULT_DELETED_DIRECTORY);
  return result;
}

static esp_err_t exists(const char *path, bool *out_exists) {
  struct stat info;
  *out_exists = stat(path, &info) == 0;
  return *out_exists || errno == ENOENT ? ESP_OK : ESP_FAIL;
}

static esp_err_t remove_directory(const char *path) {
  const char *names[] = {"vault0.bin", "vault1.bin", "vault0.bin.tmp", "vault1.bin.tmp"};
  char file[VAULT_PATH_SIZE];
  for (size_t index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
    snprintf(file, sizeof(file), "%s/%s", path, names[index]);
    if (unlink(file) != 0 && errno != ENOENT)
      return ESP_FAIL;
  }
  return rmdir(path) == 0 || errno == ENOENT ? ESP_OK : ESP_FAIL;
}

static esp_err_t recover_directories(void) {
  bool active = false, previous = false, deleted = false, stage = false;
  esp_err_t result = exists(AUTH_VAULT_DIRECTORY, &active);
  if (result == ESP_OK)
    result = exists(VAULT_PREVIOUS_DIRECTORY, &previous);
  if (result == ESP_OK)
    result = exists(VAULT_DELETED_DIRECTORY, &deleted);
  if (result == ESP_OK)
    result = exists(VAULT_STAGE_DIRECTORY, &stage);
  if (result != ESP_OK)
    return result;
  if (deleted) {
    if (active)
      return ESP_ERR_INVALID_STATE;
    result = remove_directory(VAULT_PREVIOUS_DIRECTORY);
    if (result == ESP_OK)
      result = remove_directory(VAULT_STAGE_DIRECTORY);
    if (result == ESP_OK)
      result = remove_directory(VAULT_DELETED_DIRECTORY);
    return result;
  }
  if (!active && !previous && stage)
    return ESP_ERR_INVALID_STATE;
  if (!active && previous && rename(VAULT_PREVIOUS_DIRECTORY, AUTH_VAULT_DIRECTORY) != 0)
    return ESP_FAIL;
  return ESP_OK;
}

static uint64_t read_le(const uint8_t *bytes, size_t size) {
  uint64_t value = 0;
  for (size_t i = 0; i < size; ++i)
    value |= (uint64_t)bytes[i] << (VAULT_BYTE_BITS * i);
  return value;
}

static void write_le(uint8_t *bytes, uint64_t value, size_t size) {
  for (size_t i = 0; i < size; ++i)
    bytes[i] = (uint8_t)(value >> (VAULT_BYTE_BITS * i));
}

static esp_err_t read_file(const char *path, uint8_t *buffer) {
  struct stat info;
  if (stat(path, &info) != 0)
    return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  if (!S_ISREG(info.st_mode) || info.st_size != VAULT_FILE_SIZE)
    return ESP_ERR_INVALID_SIZE;
  FILE *file = fopen(path, "rb");
  if (file == NULL)
    return ESP_FAIL;
  bool ok = fread(buffer, 1, VAULT_FILE_SIZE, file) == VAULT_FILE_SIZE;
  if (ok)
    ok = fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0)
    ok = false;
  return ok ? ESP_OK : ESP_FAIL;
}

static bool valid_header(const uint8_t *buffer) {
  if (memcmp(buffer, MAGIC, sizeof(MAGIC)) != 0 ||
      read_le(buffer + VAULT_VERSION_OFFSET, sizeof(uint32_t)) != VAULT_VERSION ||
      read_le(buffer + VAULT_GENERATION_OFFSET, sizeof(uint64_t)) == 0 ||
      read_le(buffer + VAULT_SIZE_OFFSET, sizeof(uint32_t)) != VAULT_BODY_SIZE ||
      read_le(buffer + VAULT_KDF_OFFSET, sizeof(uint32_t)) != AUTH_CRYPTO_KDF_ITERATIONS)
    return false;
  for (size_t i = VAULT_KDF_OFFSET + sizeof(uint32_t); i < VAULT_HEADER_SIZE; ++i)
    if (buffer[i] != 0)
      return false;
  return true;
}

static bool valid_kind(uint32_t kind) {
  return kind == AUTH_VAULT_KIND_OTP || kind == AUTH_VAULT_KIND_FIDO_PIN ||
         kind == AUTH_VAULT_KIND_FIDO_CREDENTIAL || kind == AUTH_VAULT_KIND_FIDO_COUNTER;
}

static bool valid_records(const uint8_t *records) {
  for (size_t index = 0; index < AUTH_VAULT_RECORD_COUNT; ++index) {
    const uint8_t *record = records + index * VAULT_RECORD_SIZE;
    uint32_t kind = (uint32_t)read_le(record + VAULT_KIND_OFFSET, sizeof(kind));
    size_t size = (size_t)read_le(record + VAULT_DATA_SIZE_OFFSET, sizeof(uint32_t));
    if (kind == 0) {
      for (size_t byte = 0; byte < VAULT_RECORD_SIZE; ++byte)
        if (record[byte] != 0)
          return false;
    } else if (!valid_kind(kind) || size == 0 || size > AUTH_VAULT_DATA_MAX ||
               read_le(record, sizeof(uint32_t)) != index + 1) {
      return false;
    }
  }
  return true;
}

static esp_err_t crypt_file(auth_vault_t *vault, uint8_t *buffer, bool is_encrypt) {
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_key_id_t key = 0;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
  psa_set_key_algorithm(&attributes, PSA_ALG_GCM);
  psa_set_key_usage_flags(&attributes, is_encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
  psa_status_t status = psa_import_key(&attributes, vault->key, sizeof(vault->key), &key);
  size_t written = 0;
  if (status == PSA_SUCCESS) {
    if (is_encrypt)
      status = psa_aead_encrypt(key,
                                PSA_ALG_GCM,
                                buffer + VAULT_NONCE_OFFSET,
                                VAULT_NONCE_SIZE,
                                buffer,
                                VAULT_HEADER_SIZE,
                                buffer + VAULT_HEADER_SIZE,
                                VAULT_BODY_SIZE,
                                buffer + VAULT_HEADER_SIZE,
                                VAULT_BODY_SIZE + VAULT_TAG_SIZE,
                                &written);
    else
      status = psa_aead_decrypt(key,
                                PSA_ALG_GCM,
                                buffer + VAULT_NONCE_OFFSET,
                                VAULT_NONCE_SIZE,
                                buffer,
                                VAULT_HEADER_SIZE,
                                buffer + VAULT_HEADER_SIZE,
                                VAULT_BODY_SIZE + VAULT_TAG_SIZE,
                                buffer + VAULT_HEADER_SIZE,
                                VAULT_BODY_SIZE,
                                &written);
  }
  psa_status_t cleanup = psa_destroy_key(key);
  psa_reset_key_attributes(&attributes);
  if (status == PSA_SUCCESS)
    status = cleanup;
  return status == PSA_SUCCESS && written == VAULT_BODY_SIZE + (is_encrypt ? VAULT_TAG_SIZE : 0)
             ? ESP_OK
             : ESP_FAIL;
}

static esp_err_t write_snapshot(auth_vault_t *vault, const char *path, uint64_t next_generation) {
  uint8_t *buffer = heap_caps_calloc(1, VAULT_FILE_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate vault save buffer");
    return ESP_ERR_NO_MEM;
  }
  memcpy(buffer, MAGIC, sizeof(MAGIC));
  write_le(buffer + VAULT_VERSION_OFFSET, VAULT_VERSION, sizeof(uint32_t));
  write_le(buffer + VAULT_GENERATION_OFFSET, next_generation, sizeof(next_generation));
  write_le(buffer + VAULT_SIZE_OFFSET, VAULT_BODY_SIZE, sizeof(uint32_t));
  write_le(buffer + VAULT_KDF_OFFSET, AUTH_CRYPTO_KDF_ITERATIONS, sizeof(uint32_t));
  memcpy(buffer + VAULT_SALT_OFFSET, vault->salt, sizeof(vault->salt));
  memcpy(buffer + VAULT_HEADER_SIZE, vault->records, sizeof(vault->records));
  esp_err_t result = ESP_FAIL;
  if (psa_generate_random(buffer + VAULT_NONCE_OFFSET, VAULT_NONCE_SIZE) != PSA_SUCCESS)
    goto cleanup;
  result = crypt_file(vault, buffer, true);
  if (result != ESP_OK)
    goto cleanup;
  result = storage_write_atomic(path, buffer, VAULT_FILE_SIZE);
  if (result != ESP_OK)
    goto cleanup;
  result = read_file(path, buffer);
  if (result == ESP_OK && (!valid_header(buffer) || read_le(buffer + VAULT_GENERATION_OFFSET,
                                                            sizeof(uint64_t)) != next_generation))
    result = ESP_FAIL;
  if (result == ESP_OK)
    result = crypt_file(vault, buffer, false);
  if (result == ESP_OK &&
      memcmp(buffer + VAULT_HEADER_SIZE, vault->records, sizeof(vault->records)) != 0)
    result = ESP_FAIL;
cleanup:
  auth_crypto_wipe(buffer, VAULT_FILE_SIZE);
  free(buffer);
  return result;
}

static esp_err_t save(auth_vault_t *vault) {
  if (vault->is_faulted || vault->generation == UINT64_MAX)
    return ESP_ERR_INVALID_STATE;
  uint64_t generation = vault->generation + 1;
  esp_err_t result = write_snapshot(vault, PATHS[generation % VAULT_SLOT_COUNT], generation);
  if (result == ESP_OK)
    vault->generation = generation;
  else {
    vault->is_faulted = true;
    ESP_LOGE(TAG, "Vault save unconfirmed; close and reopen required");
  }
  return result;
}
