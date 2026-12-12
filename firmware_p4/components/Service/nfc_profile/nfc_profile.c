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

#include "nfc_profile.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "nfc_flipper_file.h"
#include "nfc_plus_file.h"
#include "nfc_t2t_file.h"
#include "nfc_v_file.h"
#include "vfs_sdcard.h"

#define TYPE2_ATQA_FIRST 0x44U
#ifndef NFC_PROFILE_DIRECTORY
#define NFC_PROFILE_DIRECTORY "/sdcard/nfc/dumps"
#endif
#define PROFILE_PATH_BYTES   (sizeof(NFC_PROFILE_DIRECTORY) + NFC_PROFILE_NAME_BYTES)
#define PROFILE_SUFFIX_BYTES 4U

typedef union {
  mfc_emu_card_data_t classic;
  nfc_plus_file_t plus;
  nfc_t2t_file_t type2;
  iso15693_listener_card_t vicinity;
} nfc_profile_scratch_t;

static const char *TAG = "NFC_PROFILE";

static hb_nfc_protocol_t normalize_protocol(hb_nfc_protocol_t protocol);

static esp_err_t inspect_file(const char *path,
                              hb_nfc_protocol_t protocol,
                              nfc_profile_scratch_t *scratch,
                              nfc_profile_identity_t *out_identity);

esp_err_t nfc_profile_list(const nfc_profile_query_t *query, nfc_profile_page_t *out_page) {
  if (out_page == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_page, 0, sizeof(*out_page));
  if (query == NULL || query->identity.uid_len == 0 ||
      query->identity.uid_len > NFC_PROFILE_UID_CAPACITY)
    return ESP_ERR_INVALID_ARG;
  hb_nfc_protocol_t protocol = normalize_protocol(query->identity.protocol);
  if (protocol != HB_PROTO_MF_CLASSIC && protocol != HB_PROTO_MF_PLUS &&
      protocol != HB_PROTO_MF_ULTRALIGHT && protocol != HB_PROTO_ISO15693)
    return ESP_ERR_NOT_SUPPORTED;
  if (!vfs_sdcard_try_acquire())
    return ESP_ERR_INVALID_STATE;

  esp_err_t error = ESP_OK;
  DIR *directory = NULL;
  nfc_profile_scratch_t *scratch = NULL;
  uint32_t position = 0;
  uint16_t inspected = 0;
  directory = opendir(NFC_PROFILE_DIRECTORY);
  if (directory == NULL) {
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    goto cleanup;
  }
  scratch = heap_caps_calloc(1, sizeof(*scratch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (scratch == NULL) {
    ESP_LOGE(TAG, "Cannot allocate profile catalog scratch");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  while (true) {
    if (query->should_cancel != NULL && query->should_cancel(query->context)) {
      error = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
    errno = 0;
    struct dirent *entry = readdir(directory);
    if (entry == NULL) {
      if (errno != 0)
        error = ESP_FAIL;
      break;
    }
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
      continue;
    if (position == UINT32_MAX) {
      error = ESP_ERR_INVALID_SIZE;
      goto cleanup;
    }
    if (position++ < query->cursor)
      continue;
    out_page->next_cursor = position;
    inspected++;
    size_t name_length = strlen(entry->d_name);
    if (name_length > PROFILE_SUFFIX_BYTES && name_length < NFC_PROFILE_NAME_BYTES &&
        (strcmp(entry->d_name + name_length - PROFILE_SUFFIX_BYTES, ".nfc") == 0 ||
         (protocol == HB_PROTO_MF_CLASSIC &&
          strcmp(entry->d_name + name_length - PROFILE_SUFFIX_BYTES, ".bin") == 0))) {
      char path[PROFILE_PATH_BYTES];
      snprintf(path, sizeof(path), "%s/%s", NFC_PROFILE_DIRECTORY, entry->d_name);
      struct stat info;
      if (stat(path, &info) != 0) {
        error = ESP_FAIL;
        goto cleanup;
      }
      if (S_ISREG(info.st_mode)) {
        nfc_profile_identity_t identity = {0};
        memset(scratch, 0, sizeof(*scratch));
        esp_err_t parsed = inspect_file(path, protocol, scratch, &identity);
        if (parsed != ESP_OK && parsed != ESP_ERR_INVALID_RESPONSE &&
            parsed != ESP_ERR_INVALID_SIZE && parsed != ESP_ERR_NOT_SUPPORTED) {
          error = parsed;
          goto cleanup;
        }
        if (parsed != ESP_OK) {
          out_page->rejected_files++;
        } else if (nfc_profile_matches(&query->identity, &identity)) {
          nfc_profile_entry_t *result = &out_page->entries[out_page->count++];
          memcpy(result->name, entry->d_name, name_length + 1);
          result->identity = identity;
        }
      }
    }
    if (inspected >= NFC_PROFILE_SCAN_BATCH || out_page->count == NFC_PROFILE_PAGE_ENTRIES) {
      out_page->has_more = true;
      break;
    }
  }
  if (query->should_cancel != NULL && query->should_cancel(query->context))
    error = ESP_ERR_INVALID_STATE;
cleanup:
  free(scratch);
  if (directory != NULL && closedir(directory) != 0 && error == ESP_OK)
    error = ESP_FAIL;
  vfs_sdcard_release();
  if (error != ESP_OK)
    memset(out_page, 0, sizeof(*out_page));
  return error;
}

esp_err_t nfc_profile_inspect(const char *path,
                              hb_nfc_protocol_t protocol,
                              nfc_profile_identity_t *out_identity) {
  if (out_identity == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_identity, 0, sizeof(*out_identity));
  if (path == NULL || path[0] == '\0')
    return ESP_ERR_INVALID_ARG;
  protocol = normalize_protocol(protocol);
  if (protocol != HB_PROTO_MF_CLASSIC && protocol != HB_PROTO_MF_PLUS &&
      protocol != HB_PROTO_MF_ULTRALIGHT && protocol != HB_PROTO_ISO15693)
    return ESP_ERR_NOT_SUPPORTED;
  if (!vfs_sdcard_try_acquire())
    return ESP_ERR_INVALID_STATE;

  esp_err_t error = ESP_ERR_NO_MEM;
  nfc_profile_scratch_t *scratch =
      heap_caps_calloc(1, sizeof(*scratch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (scratch == NULL) {
    ESP_LOGE(TAG, "Cannot allocate profile inspection scratch");
    goto cleanup;
  }
  error = inspect_file(path, protocol, scratch, out_identity);
cleanup:
  free(scratch);
  vfs_sdcard_release();
  if (error != ESP_OK)
    memset(out_identity, 0, sizeof(*out_identity));
  return error;
}

bool nfc_profile_matches(const nfc_profile_identity_t *saved,
                         const nfc_profile_identity_t *profile) {
  return saved != NULL && profile != NULL && saved->uid_len > 0 &&
         saved->uid_len <= NFC_PROFILE_UID_CAPACITY && saved->uid_len == profile->uid_len &&
         normalize_protocol(saved->protocol) == normalize_protocol(profile->protocol) &&
         memcmp(saved->uid, profile->uid, saved->uid_len) == 0;
}

static hb_nfc_protocol_t normalize_protocol(hb_nfc_protocol_t protocol) {
  return protocol == HB_PROTO_SLIX ? HB_PROTO_ISO15693 : protocol;
}

static esp_err_t inspect_file(const char *path,
                              hb_nfc_protocol_t protocol,
                              nfc_profile_scratch_t *scratch,
                              nfc_profile_identity_t *out_identity) {
  esp_err_t error;
  const uint8_t *uid = NULL;
  const uint8_t *atqa = NULL;
  uint8_t uid_len = 0;
  uint8_t sak = 0;
  switch (protocol) {
    case HB_PROTO_MF_CLASSIC:
      error = nfc_flipper_file_load_classic_dump(path, &scratch->classic);
      uid = scratch->classic.uid;
      uid_len = scratch->classic.uid_len;
      atqa = scratch->classic.atqa;
      sak = scratch->classic.sak;
      break;
    case HB_PROTO_MF_PLUS:
      error = nfc_plus_file_load(path, &scratch->plus);
      uid = scratch->plus.identity.uid;
      uid_len = scratch->plus.identity.uid_len;
      atqa = scratch->plus.identity.atqa;
      sak = scratch->plus.identity.sak;
      break;
    case HB_PROTO_MF_ULTRALIGHT:
      error = nfc_t2t_file_load(path, &scratch->type2);
      uid = scratch->type2.config.uid;
      uid_len = scratch->type2.config.uid_len;
      out_identity->atqa[0] = TYPE2_ATQA_FIRST;
      break;
    case HB_PROTO_ISO15693:
      error = nfc_v_file_load(path, &scratch->vicinity);
      uid = scratch->vicinity.uid;
      uid_len = sizeof(scratch->vicinity.uid);
      break;
    default:
      return ESP_ERR_NOT_SUPPORTED;
  }
  if (error != ESP_OK)
    return error;
  if (uid_len == 0 || uid_len > NFC_PROFILE_UID_CAPACITY)
    return ESP_ERR_INVALID_RESPONSE;
  out_identity->protocol = protocol;
  out_identity->uid_len = uid_len;
  memcpy(out_identity->uid, uid, uid_len);
  if (atqa != NULL)
    memcpy(out_identity->atqa, atqa, sizeof(out_identity->atqa));
  out_identity->sak = sak;
  return ESP_OK;
}
