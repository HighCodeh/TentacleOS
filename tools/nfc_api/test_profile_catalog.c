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

#include "nfc_profile_catalog.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static const char OWNER, OTHER;
static void (*s_worker)(void *);
static void *s_argument;
static bool s_fail_alloc, s_fail_task, s_release_during_scan;
static esp_err_t s_scan_error;

void *heap_caps_calloc(size_t count, size_t size, unsigned caps) {
  assert(caps == 3);
  return s_fail_alloc ? NULL : calloc(count, size);
}
int xTaskCreatePinnedToCore(void (*worker)(void *), const char *name, unsigned stack,
                           void *argument, unsigned priority, void *handle, unsigned core) {
  (void)name;
  assert(stack == 4096 && priority == 4 && core == 0 && handle == NULL);
  if (s_fail_task)
    return 0;
  s_worker = worker;
  s_argument = argument;
  return 1;
}
void vTaskDelete(void *task) {
  assert(task == NULL);
}
esp_err_t nfc_profile_list(const nfc_profile_query_t *query, nfc_profile_page_t *out_page) {
  assert(query->identity.uid_len == 4);
  assert(query->should_cancel != NULL);
  if (s_release_during_scan)
    assert(nfc_profile_catalog_release(&OWNER) == ESP_ERR_INVALID_STATE);
  if (query->should_cancel(query->context))
    return ESP_ERR_INVALID_STATE;
  out_page->count = 1;
  out_page->next_cursor = query->cursor + 1;
  out_page->entries[0].identity = query->identity;
  return s_scan_error;
}
static void run_worker(void) {
  assert(s_worker != NULL);
  void (*worker)(void *) = s_worker;
  void *argument = s_argument;
  s_worker = NULL;
  s_argument = NULL;
  worker(argument);
}
int main(void) {
  nfc_profile_query_t query = {.identity = {.uid_len = 4}};
  nfc_profile_page_t page;
  nfc_profile_catalog_status_t status;
  uint32_t first, second, rejected;
  assert(nfc_profile_catalog_start(&OWNER, &query, &first) == ESP_OK && first != 0);
  assert(nfc_profile_catalog_is_active());
  assert(nfc_profile_catalog_get(&OWNER, first, &status, &page) == ESP_OK);
  assert(status.is_running && page.count == 0);
  assert(nfc_profile_catalog_start(&OTHER, &query, &rejected) == ESP_ERR_INVALID_STATE);
  assert(nfc_profile_catalog_release(&OTHER) == ESP_ERR_INVALID_STATE);
  run_worker();
  assert(!nfc_profile_catalog_is_active());
  assert(nfc_profile_catalog_get(&OWNER, first, &status, &page) == ESP_OK);
  assert(!status.is_running && status.error == ESP_OK && page.count == 1);
  assert(nfc_profile_catalog_start(&OTHER, &query, &rejected) == ESP_ERR_INVALID_STATE);
  query.cursor = page.next_cursor;
  assert(nfc_profile_catalog_start(&OWNER, &query, &second) == ESP_OK && second != first);
  assert(nfc_profile_catalog_get(&OWNER, first, &status, &page) == ESP_ERR_INVALID_STATE);
  assert(nfc_profile_catalog_release(&OWNER) == ESP_ERR_INVALID_STATE);
  assert(nfc_profile_catalog_get(&OWNER, second, &status, &page) == ESP_ERR_INVALID_STATE);
  run_worker();
  assert(nfc_profile_catalog_release(&OWNER) == ESP_OK);
  assert(nfc_profile_catalog_release(&OWNER) == ESP_OK);
  s_release_during_scan = true;
  assert(nfc_profile_catalog_start(&OWNER, &query, &first) == ESP_OK);
  run_worker();
  assert(!nfc_profile_catalog_is_active());
  assert(nfc_profile_catalog_get(&OWNER, first, &status, &page) == ESP_ERR_INVALID_STATE);
  s_release_during_scan = false;
  s_scan_error = ESP_ERR_NO_MEM;
  assert(nfc_profile_catalog_start(&OWNER, &query, &first) == ESP_OK);
  run_worker();
  assert(nfc_profile_catalog_get(&OWNER, first, &status, &page) == ESP_OK);
  assert(status.error == ESP_ERR_NO_MEM && page.count == 0);
  assert(nfc_profile_catalog_release(&OWNER) == ESP_OK);
  s_fail_alloc = true;
  assert(nfc_profile_catalog_start(&OWNER, &query, &first) == ESP_ERR_NO_MEM && first == 0);
  assert(!nfc_profile_catalog_is_active());
  s_fail_alloc = false;
  s_fail_task = true;
  assert(nfc_profile_catalog_start(&OWNER, &query, &first) == ESP_ERR_NO_MEM && first == 0);
  assert(!nfc_profile_catalog_is_active());
  assert(nfc_profile_catalog_release(&OWNER) == ESP_OK);
  return 0;
}
