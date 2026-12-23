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

#include "rfid_favorites.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "rfid_text.h"

#define HEADER_LENGTH (sizeof(RFID_FAVORITES_HEADER) - 1U)

static const char *TAG = "RFID_FAVORITES";

static uint8_t
find_path(const rfid_favorites_catalog_t *catalog, const char *folder, const char *name);
static void remove_at(rfid_favorites_catalog_t *catalog, uint8_t index);

esp_err_t rfid_favorites_decode(rfid_favorites_catalog_t *catalog, size_t size) {
  if (!catalog)
    return ESP_ERR_INVALID_ARG;
  catalog->count = 0;
  if (size >= sizeof(catalog->text) || size < HEADER_LENGTH ||
      memcmp(catalog->text, RFID_FAVORITES_HEADER, HEADER_LENGTH) ||
      memchr(catalog->text, '\0', size))
    return ESP_ERR_INVALID_RESPONSE;
  catalog->text[size] = 0;
  char *line = catalog->text + HEADER_LENGTH;
  while (*line) {
    char *end = strchr(line, '\n');
    if (!end || catalog->count == RFID_FILE_FAVORITE_MAX || *line == '/')
      goto invalid;
    *end = 0;
    char *separator = strrchr(line, '/');
    if (separator)
      *separator = 0;
    const char *name = separator ? separator + 1 : line;
    const char *folder = separator ? line : "";
    if (!rfid_text_folder_is_writable(folder) || !rfid_text_file_is_valid(name) ||
        find_path(catalog, folder, name) != catalog->count)
      goto invalid;
    strcpy(catalog->entries[catalog->count].folder, folder);
    strcpy(catalog->entries[catalog->count].name, name);
    catalog->count++;
    line = end + 1;
  }
  return ESP_OK;

invalid:
  catalog->count = 0;
  return ESP_ERR_INVALID_RESPONSE;
}

esp_err_t rfid_favorites_encode(rfid_favorites_catalog_t *catalog, size_t *out_size) {
  if (!catalog || !out_size || catalog->count > RFID_FILE_FAVORITE_MAX)
    return ESP_ERR_INVALID_ARG;
  *out_size = 0;
  size_t used = HEADER_LENGTH;
  memcpy(catalog->text, RFID_FAVORITES_HEADER, sizeof(RFID_FAVORITES_HEADER));
  for (uint8_t i = 0; i < catalog->count; i++) {
    const rfid_file_path_t *path = &catalog->entries[i];
    if (!rfid_text_folder_is_writable(path->folder) || !rfid_text_file_is_valid(path->name) ||
        find_path(catalog, path->folder, path->name) != i)
      return ESP_ERR_INVALID_ARG;
    size_t available = sizeof(catalog->text) - used;
    int written = snprintf(catalog->text + used,
                           available,
                           "%s%s%s\n",
                           path->folder,
                           *path->folder ? "/" : "",
                           path->name);
    if (written < 0 || (size_t)written >= available) {
      ESP_LOGE(TAG, "Favorite path exceeds index buffer");
      return ESP_ERR_INVALID_SIZE;
    }
    used += written;
  }
  *out_size = used;
  return ESP_OK;
}

esp_err_t rfid_favorites_apply(rfid_favorites_catalog_t *catalog,
                               const rfid_file_favorite_query_t *query,
                               const char *folder,
                               const char *name,
                               bool *out_changed,
                               rfid_file_favorites_t *out_page) {
  if (!catalog || !out_changed || !out_page || catalog->count > RFID_FILE_FAVORITE_MAX ||
      !rfid_text_favorite_query_is_valid(query, folder, name))
    return ESP_ERR_INVALID_ARG;
  *out_changed = false;
  memset(out_page, 0, sizeof(*out_page));
  uint8_t position = query->page * RFID_FILE_PATH_PAGE_SIZE;
  if (query->action == RFID_FAVORITE_LIST) {
    if (position && position >= catalog->count)
      return ESP_ERR_NOT_FOUND;
  } else {
    position = find_path(catalog, folder, name);
    if (position == catalog->count) {
      if (query->action != RFID_FAVORITE_PIN)
        return ESP_ERR_NOT_FOUND;
      if (catalog->count == RFID_FILE_FAVORITE_MAX)
        return ESP_ERR_INVALID_SIZE;
      strcpy(catalog->entries[position].folder, folder);
      strcpy(catalog->entries[position].name, name);
      catalog->count++;
      *out_changed = true;
    } else if (query->action == RFID_FAVORITE_PIN &&
               strcmp(catalog->entries[position].name, name)) {
      strcpy(catalog->entries[position].name, name);
      *out_changed = true;
    } else if (query->action == RFID_FAVORITE_UNPIN) {
      remove_at(catalog, position);
      if (position && position == catalog->count)
        position--;
      *out_changed = true;
    } else if (query->action == RFID_FAVORITE_UP || query->action == RFID_FAVORITE_DOWN) {
      bool up = query->action == RFID_FAVORITE_UP;
      if (up ? !position : position + 1U == catalog->count)
        return ESP_ERR_NOT_ALLOWED;
      uint8_t target = up ? position - 1U : position + 1U;
      rfid_file_path_t previous = catalog->entries[target];
      catalog->entries[target] = catalog->entries[position];
      catalog->entries[position] = previous;
      position = target;
      *out_changed = true;
    }
  }
  out_page->position = position;
  out_page->action = query->action;
  out_page->total = catalog->count;
  uint8_t start = position - position % RFID_FILE_PATH_PAGE_SIZE;
  uint8_t remaining = catalog->count - start;
  out_page->paths.has_more = remaining > RFID_FILE_PATH_PAGE_SIZE;
  out_page->paths.count = out_page->paths.has_more ? RFID_FILE_PATH_PAGE_SIZE : remaining;
  memcpy(out_page->paths.entries,
         catalog->entries + start,
         out_page->paths.count * sizeof(rfid_file_path_t));
  return ESP_OK;
}

esp_err_t rfid_favorites_retarget(rfid_favorites_catalog_t *catalog,
                                  const char *folder,
                                  const char *name,
                                  const char *new_folder,
                                  const char *new_name,
                                  bool *out_changed) {
  if (!catalog || !out_changed || !folder || !name || catalog->count > RFID_FILE_FAVORITE_MAX ||
      (!!new_name != !!new_folder))
    return ESP_ERR_INVALID_ARG;
  *out_changed = false;
  uint8_t index = find_path(catalog, folder, name);
  if (index == catalog->count)
    return ESP_OK;
  if (!new_name) {
    remove_at(catalog, index);
  } else {
    if (!rfid_text_folder_is_writable(new_folder) || !rfid_text_file_is_valid(new_name))
      return ESP_ERR_INVALID_ARG;
    uint8_t other = find_path(catalog, new_folder, new_name);
    if (other < catalog->count && other != index)
      return RFID_FILE_ERR_NAME_IN_USE;
    strcpy(catalog->entries[index].folder, new_folder);
    strcpy(catalog->entries[index].name, new_name);
  }
  *out_changed = true;
  return ESP_OK;
}

static uint8_t
find_path(const rfid_favorites_catalog_t *catalog, const char *folder, const char *name) {
  for (uint8_t i = 0; i < catalog->count; i++) {
    if (rfid_text_path_matches(&catalog->entries[i], folder, name))
      return i;
  }
  return catalog->count;
}

static void remove_at(rfid_favorites_catalog_t *catalog, uint8_t index) {
  catalog->count--;
  if (index < catalog->count) {
    memmove(catalog->entries + index,
            catalog->entries + index + 1U,
            (catalog->count - index) * sizeof(rfid_file_path_t));
  }
  memset(&catalog->entries[catalog->count], 0, sizeof(rfid_file_path_t));
}
