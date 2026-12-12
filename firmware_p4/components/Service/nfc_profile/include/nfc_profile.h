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

#ifndef NFC_PROFILE_H
#define NFC_PROFILE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "highboy_nfc_compat.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NFC_PROFILE_UID_CAPACITY 10U
#define NFC_PROFILE_ATQA_BYTES   2U
#define NFC_PROFILE_PAGE_ENTRIES 4U
#define NFC_PROFILE_NAME_BYTES   128U
#define NFC_PROFILE_SCAN_BATCH   16U

typedef struct {
  hb_nfc_protocol_t protocol;
  uint8_t uid[NFC_PROFILE_UID_CAPACITY];
  uint8_t uid_len;
  uint8_t atqa[NFC_PROFILE_ATQA_BYTES];
  uint8_t sak;
} nfc_profile_identity_t;

typedef bool (*nfc_profile_cancel_cb_t)(void *context);

typedef struct {
  nfc_profile_identity_t identity;
  uint32_t cursor;
  nfc_profile_cancel_cb_t should_cancel;
  void *context;
} nfc_profile_query_t;

typedef struct {
  char name[NFC_PROFILE_NAME_BYTES];
  nfc_profile_identity_t identity;
} nfc_profile_entry_t;

typedef struct {
  nfc_profile_entry_t entries[NFC_PROFILE_PAGE_ENTRIES];
  uint32_t next_cursor;
  uint16_t rejected_files;
  uint8_t count;
  bool has_more;
} nfc_profile_page_t;

/* Bounded directory batches; an empty page may still have more entries.
 * Run in a worker, with bulk output in PSRAM. Cancellation clears output.
 * Cursor is a directory position, not a persistent file identity. */
esp_err_t nfc_profile_list(const nfc_profile_query_t *query, nfc_profile_page_t *out_page);

/* Uses the native full-file parser; never starts the radio. Clears output on error.
 * Caller supplies an SD path and a concrete supported protocol. */
esp_err_t nfc_profile_inspect(const char *path,
                              hb_nfc_protocol_t protocol,
                              nfc_profile_identity_t *out_identity);
bool nfc_profile_matches(const nfc_profile_identity_t *saved,
                         const nfc_profile_identity_t *profile);

#ifdef __cplusplus
}
#endif
#endif
