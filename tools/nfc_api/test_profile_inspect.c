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

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "nfc_flipper_file.h"
#include "nfc_plus_file.h"
#include "nfc_t2t_file.h"
#include "nfc_v_file.h"

static bool s_sd_available = true;
static bool s_allocation_fails;
static int s_leases;
static int s_calls;
static int s_parser_error;
static uint8_t s_uid_len = 4;

bool vfs_sdcard_try_acquire(void) {
  if (!s_sd_available)
    return false;
  s_leases++;
  return true;
}
void vfs_sdcard_release(void) {
  assert(s_leases == 1);
  s_leases--;
}
void *heap_caps_calloc(size_t count, size_t size, unsigned caps) {
  assert(caps == 3 && s_leases == 1);
  return s_allocation_fails ? NULL : calloc(count, size);
}
static int loaded(const char *path, uint8_t *uid) {
  assert(path != NULL);
  assert(s_leases == 1);
  s_calls++;
  uid[0] = strstr(path, "other.nfc") != NULL ? 0x43 : 0x42;
  return strstr(path, "bad.nfc") != NULL ? ESP_ERR_INVALID_RESPONSE : s_parser_error;
}
int nfc_flipper_file_load_classic_dump(const char *path, mfc_emu_card_data_t *card) {
  card->uid_len = s_uid_len;
  card->atqa[0] = 4;
  card->sak = 8;
  return loaded(path, card->uid);
}
int nfc_plus_file_load(const char *path, nfc_plus_file_t *card) {
  card->identity.uid_len = s_uid_len;
  card->identity.atqa[0] = 4;
  card->identity.sak = 0x20;
  return loaded(path, card->identity.uid);
}
int nfc_t2t_file_load(const char *path, nfc_t2t_file_t *card) {
  card->config.uid_len = s_uid_len;
  return loaded(path, card->config.uid);
}
int nfc_v_file_load(const char *path, iso15693_listener_card_t *card) {
  return loaded(path, card->uid);
}
static bool cancel_catalog(void *context) {
  int *remaining = context;
  return --(*remaining) <= 0;
}
int main(void) {
  const char *path = "/sdcard/nfc/dumps/test.nfc";
  nfc_profile_identity_t identity;
  const nfc_profile_identity_t empty = {0};
  for (int protocol = HB_PROTO_MF_CLASSIC; protocol <= HB_PROTO_ISO15693; protocol++) {
    assert(nfc_profile_inspect(path, protocol, &identity) == ESP_OK);
    assert(s_leases == 0 && s_calls == protocol + 1);
    assert(identity.protocol == (hb_nfc_protocol_t)protocol && identity.uid[0] == 0x42);
    assert(nfc_profile_matches(&identity, &identity));
    nfc_profile_identity_t other = identity;
    other.uid[1]++;
    assert(!nfc_profile_matches(&other, &identity));
    other = identity;
    other.protocol = HB_PROTO_OTHER;
    assert(!nfc_profile_matches(&other, &identity));
    s_parser_error = ESP_FAIL;
    assert(nfc_profile_inspect(path, protocol, &identity) == ESP_FAIL);
    assert(memcmp(&identity, &empty, sizeof(identity)) == 0 && s_leases == 0);
    s_parser_error = ESP_OK;
    s_calls--;
  }
  assert(nfc_profile_inspect(path, HB_PROTO_SLIX, &identity) == ESP_OK);
  assert(identity.protocol == HB_PROTO_ISO15693);
  nfc_profile_identity_t slix = identity;
  slix.protocol = HB_PROTO_SLIX;
  assert(nfc_profile_matches(&slix, &identity));
  s_uid_len = 11;
  assert(nfc_profile_inspect(path, HB_PROTO_MF_CLASSIC, &identity) == ESP_ERR_INVALID_RESPONSE);
  assert(memcmp(&identity, &empty, sizeof(identity)) == 0 && s_leases == 0);
  s_allocation_fails = true;
  assert(nfc_profile_inspect(path, HB_PROTO_MF_CLASSIC, &identity) == ESP_ERR_NO_MEM);
  assert(s_leases == 0);
  s_sd_available = false;
  assert(nfc_profile_inspect(path, HB_PROTO_MF_CLASSIC, &identity) == ESP_ERR_INVALID_STATE);
  assert(nfc_profile_inspect(path, HB_PROTO_OTHER, &identity) == ESP_ERR_NOT_SUPPORTED);
  assert(nfc_profile_inspect(NULL, HB_PROTO_MF_CLASSIC, &identity) == ESP_ERR_INVALID_ARG);
  assert(nfc_profile_inspect(path, HB_PROTO_MF_CLASSIC, NULL) == ESP_ERR_INVALID_ARG);
  assert(!nfc_profile_matches(NULL, &empty));
  assert(!nfc_profile_matches(&empty, &empty));
  assert(s_leases == 0);
  s_allocation_fails = false;
  s_sd_available = true;
  s_uid_len = 4;
  assert(nfc_profile_inspect(path, HB_PROTO_MF_CLASSIC, &identity) == ESP_OK);
  nfc_profile_query_t query = {.identity = identity};
  nfc_profile_page_t page;
  unsigned total = 0, rejected = 0, pages = 0;
  do {
    assert(nfc_profile_list(&query, &page) == ESP_OK);
    assert(page.count <= NFC_PROFILE_PAGE_ENTRIES && s_leases == 0);
    for (unsigned i = 0; i < page.count; i++) {
      assert(strncmp(page.entries[i].name, "match", 5) == 0);
      assert(nfc_profile_matches(&identity, &page.entries[i].identity));
    }
    if (page.has_more)
      assert(page.next_cursor > query.cursor);
    query.cursor = page.next_cursor;
    total += page.count;
    rejected += page.rejected_files;
    assert(++pages < 20);
  } while (page.has_more);
  assert(total == 8 && rejected == 1 && pages >= 2);
  int remaining = 3;
  query.cursor = 0;
  query.should_cancel = cancel_catalog;
  query.context = &remaining;
  assert(nfc_profile_list(&query, &page) == ESP_ERR_INVALID_STATE);
  const nfc_profile_page_t empty_page = {0};
  assert(memcmp(&page, &empty_page, sizeof(page)) == 0 && s_leases == 0);
  query.should_cancel = NULL;
  s_parser_error = ESP_FAIL;
  assert(nfc_profile_list(&query, &page) == ESP_FAIL);
  assert(memcmp(&page, &empty_page, sizeof(page)) == 0 && s_leases == 0);
  s_parser_error = ESP_OK;
  s_allocation_fails = true;
  assert(nfc_profile_list(&query, &page) == ESP_ERR_NO_MEM && s_leases == 0);
  s_sd_available = false;
  assert(nfc_profile_list(&query, &page) == ESP_ERR_INVALID_STATE && s_leases == 0);
  return 0;
}
