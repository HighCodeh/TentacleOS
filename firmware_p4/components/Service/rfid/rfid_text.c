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

#include "rfid_text.h"

#include <string.h>
#include <strings.h>

#include "esp_log.h"

#define REPORT_EXTENSION        ".txt"
#define RAW_ASK_SUFFIX          ".ask" RFID_FILE_RAW_EXTENSION
#define RAW_PSK_SUFFIX          ".psk" RFID_FILE_RAW_EXTENSION
#define RAW_PART_SUFFIX_SIZE    (sizeof(RAW_ASK_SUFFIX) - 1U)
#define ASSET_FOLDER            "assets"
#define FORBIDDEN_CHARACTERS    "/\\:\"*?<>|"
#define ASCII_DELETE            0x7FU
#define UTF8_FIRST_CONTINUATION 0x80U
#define UTF8_LAST_CONTINUATION  0xBFU
#define UTF8_MIN_TWO            0xC2U
#define UTF8_PAIR_SIZE          2U
#define UTF8_MIN_THREE          0xE0U
#define UTF8_SURROGATES         0xEDU
#define UTF8_MIN_FOUR           0xF0U
#define UTF8_MAX_FOUR           0xF4U
#define UTF8_THREE_SECOND_MIN   0xA0U
#define UTF8_FOUR_SECOND_MIN    0x90U

_Static_assert(sizeof(RAW_ASK_SUFFIX) == sizeof(RAW_PSK_SUFFIX), "RAW suffix sizes must match");

static const char *TAG = "RFID_TEXT";
static const char *const s_raw_issues[RFID_RAW_ISSUE_COUNT] = {
    [RFID_RAW_ISSUE_SHORT_HEADER] = "Short header",
    [RFID_RAW_ISSUE_SIGNATURE] = "Bad signature",
    [RFID_RAW_ISSUE_VERSION] = "Bad version",
    [RFID_RAW_ISSUE_CARRIER] = "Invalid carrier",
    [RFID_RAW_ISSUE_DUTY] = "Invalid duty",
    [RFID_RAW_ISSUE_BLOCK_LIMIT] = "Bad block limit",
    [RFID_RAW_ISSUE_MISSING_BODY] = "Missing body",
    [RFID_RAW_ISSUE_SHORT_LENGTH] = "Short block header",
    [RFID_RAW_ISSUE_BLOCK_LENGTH] = "Bad block length",
    [RFID_RAW_ISSUE_SHORT_BLOCK] = "Short block",
    [RFID_RAW_ISSUE_OVERFLOW] = "Counter overflow",
    [RFID_RAW_ISSUE_ENCODING] = "Invalid counter",
    [RFID_RAW_ISSUE_SHORT_COUNTER] = "Short counter",
    [RFID_RAW_ISSUE_SHORT_PAIR] = "Incomplete pair",
};
// Only these non-ASCII case pairs have both forms in the card's CP437 alphabet.
static const char s_fat_case_pairs[][sizeof("Ää")] = {
    "Ää", "Åå", "Ææ", "Çç", "Éé", "Ññ", "Öö", "Üü", "Σσ", "Φφ"};

static bool valid_characters(const uint8_t *bytes, size_t length, bool is_report);
static bool
valid_location(const rfid_file_page_t *page, const char *folder, const char *name, bool is_raw);
static uint8_t fold_ascii(uint8_t byte);
static const char *fold_pair(const char *text);
static bool
valid_entries(const rfid_file_page_t *page, const char *folder, const char *after, bool is_raw);

const char *rfid_text_raw_issue(rfid_file_raw_issue_t issue) {
  if (issue <= RFID_RAW_ISSUE_NONE || issue >= RFID_RAW_ISSUE_COUNT)
    return NULL;
  return s_raw_issues[issue];
}

bool rfid_text_name_is_valid(const char *name, bool is_report) {
  if (name == NULL)
    return false;
  const char *extension = is_report ? REPORT_EXTENSION : RFID_FILE_EXTENSION;
  size_t suffix = strlen(extension);
  size_t length = strnlen(name, RFID_FILE_NAME_SIZE);
  return length > suffix && length < RFID_FILE_NAME_SIZE && name[0] != '.' &&
         (is_report ? strcmp(name + length - suffix, extension)
                    : strcasecmp(name + length - suffix, extension)) == 0 &&
         valid_characters((const uint8_t *)name, length, false);
}

bool rfid_text_raw_name_is_valid(const char *name) {
  if (!name)
    return false;
  size_t length = strnlen(name, RFID_FILE_NAME_SIZE);
  size_t suffix = sizeof(RFID_FILE_RAW_EXTENSION) - 1U;
  return length > suffix && rfid_text_component_is_valid(name, length) &&
         strcasecmp(name + length - suffix, RFID_FILE_RAW_EXTENSION) == 0;
}

rfid_file_raw_part_t rfid_text_raw_part(const char *name) {
  if (!rfid_text_raw_name_is_valid(name))
    return RFID_RAW_PART_NONE;
  size_t length = strlen(name);
  if (length <= RAW_PART_SUFFIX_SIZE)
    return RFID_RAW_PART_NONE;
  const char *suffix = name + length - RAW_PART_SUFFIX_SIZE;
  if (!strcasecmp(suffix, RAW_ASK_SUFFIX))
    return RFID_RAW_PART_ASK;
  if (!strcasecmp(suffix, RAW_PSK_SUFFIX))
    return RFID_RAW_PART_PSK;
  return RFID_RAW_PART_NONE;
}

esp_err_t rfid_text_raw_part_name(const char *name,
                                  rfid_file_raw_part_t part,
                                  char out_name[RFID_FILE_NAME_SIZE]) {
  rfid_file_raw_part_t selected = rfid_text_raw_part(name);
  if (!out_name)
    return ESP_ERR_INVALID_ARG;
  if (!selected || (part != RFID_RAW_PART_ASK && part != RFID_RAW_PART_PSK)) {
    out_name[0] = '\0';
    return ESP_ERR_INVALID_ARG;
  }
  size_t length = strlen(name);
  memmove(out_name, name, length + 1U);
  if (part != selected) {
    strcpy(out_name + length - RAW_PART_SUFFIX_SIZE,
           part == RFID_RAW_PART_ASK ? RAW_ASK_SUFFIX : RAW_PSK_SUFFIX);
  }
  return ESP_OK;
}

bool rfid_text_file_is_valid(const char *name) {
  return rfid_text_name_is_valid(name, false) || rfid_text_raw_name_is_valid(name);
}

bool rfid_text_folder_is_visible(const char *folder) {
  if (!folder || strnlen(folder, RFID_FILE_NAME_SIZE) == RFID_FILE_NAME_SIZE)
    return false;
  if (!*folder)
    return true;
  const char *part = folder;
  for (;;) {
    const char *end = strchr(part, '/');
    size_t length = end ? (size_t)(end - part) : strlen(part);
    if (!rfid_text_component_is_valid(part, length) ||
        (length == sizeof(ASSET_FOLDER) - 1U && !memcmp(part, ASSET_FOLDER, length)))
      return false;
    if (!end)
      return true;
    part = end + 1;
  }
}

bool rfid_text_folder_is_writable(const char *folder) {
  if (!rfid_text_folder_is_visible(folder))
    return false;
  // The microSD filesystem also resolves case variants of reserved paths.
  const char *part = folder;
  while (*part) {
    const char *end = strchr(part, '/');
    size_t length = end ? (size_t)(end - part) : strlen(part);
    if (length == sizeof(ASSET_FOLDER) - 1U && !strncasecmp(part, ASSET_FOLDER, length))
      return false;
    if (!end)
      break;
    part = end + 1;
  }
  return true;
}

bool rfid_text_names_equal(const char *left, const char *right) {
  if (!left || !right)
    return false;
  size_t size = strnlen(left, RFID_FILE_NAME_SIZE);
  if (size == RFID_FILE_NAME_SIZE || strnlen(right, RFID_FILE_NAME_SIZE) != size)
    return false;
  for (size_t i = 0; i < size;) {
    uint8_t first = (uint8_t)left[i];
    if (first >= UTF8_MIN_TWO && first < UTF8_MIN_THREE && size - i >= UTF8_PAIR_SIZE) {
      if (memcmp(fold_pair(left + i), fold_pair(right + i), UTF8_PAIR_SIZE))
        return false;
      i += UTF8_PAIR_SIZE;
    } else {
      if (fold_ascii(first) != fold_ascii((uint8_t)right[i]))
        return false;
      i++;
    }
  }
  return true;
}

bool rfid_text_move_is_valid(const char *folder, const char *name, const char *destination) {
  return rfid_text_folder_is_writable(folder) && rfid_text_folder_is_writable(destination) &&
         rfid_text_file_is_valid(name) && !rfid_text_names_equal(folder, destination);
}

bool rfid_text_raw_rename_is_valid(const char *folder, const char *name, const char *destination) {
  return rfid_text_folder_is_writable(folder) && rfid_text_raw_name_is_valid(name) &&
         rfid_text_raw_name_is_valid(destination) && !rfid_text_names_equal(name, destination);
}

bool rfid_text_path_matches(const rfid_file_path_t *path, const char *folder, const char *name) {
  return path && rfid_text_names_equal(path->folder, folder) &&
         rfid_text_names_equal(path->name, name);
}

bool rfid_text_favorite_query_is_valid(const rfid_file_favorite_query_t *query,
                                       const char *folder,
                                       const char *name) {
  if (!query || !name || !folder || (unsigned)query->action >= RFID_FAVORITE_COUNT)
    return false;
  if (query->action == RFID_FAVORITE_LIST) {
    return query->page < RFID_FILE_FAVORITE_PAGES && !*folder && !*name;
  }
  return !query->page && rfid_text_folder_is_writable(folder) && rfid_text_file_is_valid(name);
}

bool rfid_text_favorites_are_valid(const rfid_file_favorites_t *result,
                                   const rfid_file_favorite_query_t *query,
                                   const char *folder,
                                   const char *name) {
  if (!result || !rfid_text_favorite_query_is_valid(query, folder, name) ||
      result->action != query->action || result->total > RFID_FILE_FAVORITE_MAX)
    return false;
  const rfid_file_paths_t *paths = &result->paths;
  uint8_t position = result->position;
  if (query->action == RFID_FAVORITE_LIST && position != query->page * RFID_FILE_PATH_PAGE_SIZE)
    return false;
  if (!result->total) {
    return !position && !paths->count && !paths->has_more &&
           (query->action == RFID_FAVORITE_LIST || query->action == RFID_FAVORITE_UNPIN);
  }
  if (position >= result->total || (query->action == RFID_FAVORITE_DOWN && !position) ||
      (query->action == RFID_FAVORITE_UP && position + 1U == result->total))
    return false;
  uint8_t row = position % RFID_FILE_PATH_PAGE_SIZE;
  uint8_t remaining = result->total - position + row;
  bool more = remaining > RFID_FILE_PATH_PAGE_SIZE;
  if (paths->count != (more ? RFID_FILE_PATH_PAGE_SIZE : remaining) || paths->has_more != more)
    return false;
  for (uint8_t i = 0; i < paths->count; i++) {
    const rfid_file_path_t *entry = &paths->entries[i];
    if (!rfid_text_folder_is_writable(entry->folder) || !rfid_text_file_is_valid(entry->name))
      return false;
    if (query->action != RFID_FAVORITE_LIST &&
        rfid_text_path_matches(entry, folder, name) !=
            (query->action != RFID_FAVORITE_UNPIN && i == row))
      return false;
    for (uint8_t j = 0; j < i; j++) {
      if (rfid_text_path_matches(&paths->entries[j], entry->folder, entry->name))
        return false;
    }
  }
  return true;
}

bool rfid_text_matches(const char *name, const char *query) {
  if (!name || !query || !*query)
    return false;
  size_t length = strnlen(name, RFID_FILE_NAME_SIZE);
  size_t size = strnlen(query, RFID_FILE_NAME_SIZE);
  if (length == RFID_FILE_NAME_SIZE || size > length)
    return false;
  for (size_t i = 0; i <= length - size; i++) {
    size_t j = 0;
    while (j < size && fold_ascii(name[i + j]) == fold_ascii(query[j]))
      j++;
    if (j == size)
      return true;
  }
  return false;
}

bool rfid_text_search_is_valid(const char *query,
                               const char *after_folder,
                               const char *after_name) {
  if (!query || !*query || !after_name || !rfid_text_folder_is_visible(after_folder))
    return false;
  size_t length = strnlen(query, RFID_FILE_NAME_SIZE);
  if (length == RFID_FILE_NAME_SIZE || !valid_characters((const uint8_t *)query, length, false))
    return false;
  if (!*after_name)
    return !*after_folder;
  return rfid_text_file_is_valid(after_name) && rfid_text_matches(after_name, query);
}

bool rfid_text_results_are_valid(const rfid_file_paths_t *paths,
                                 const char *query,
                                 const char *after_folder,
                                 const char *after_name,
                                 bool is_archive) {
  if (!paths || paths->count > RFID_FILE_PATH_PAGE_SIZE ||
      (paths->has_more && paths->count != RFID_FILE_PATH_PAGE_SIZE) ||
      !rfid_text_search_is_valid(query, after_folder, after_name) ||
      (is_archive && !rfid_text_folder_is_writable(after_folder)))
    return false;
  for (uint8_t i = 0; i < paths->count; i++) {
    const rfid_file_path_t *entry = &paths->entries[i];
    bool is_visible = is_archive ? rfid_text_folder_is_writable(entry->folder)
                                 : rfid_text_folder_is_visible(entry->folder);
    if (!is_visible || !rfid_text_file_is_valid(entry->name) ||
        !rfid_text_matches(entry->name, query))
      return false;
    int order = strcmp(entry->folder, after_folder);
    if (order < 0 || (!order && strcmp(entry->name, after_name) <= 0))
      return false;
    after_folder = entry->folder;
    after_name = entry->name;
  }
  return true;
}

bool rfid_text_component_is_valid(const char *text, size_t length) {
  return text && length && length < RFID_FILE_NAME_SIZE && text[0] != '.' && text[0] != ' ' &&
         text[length - 1] != '.' && text[length - 1] != ' ' &&
         valid_characters((const uint8_t *)text, length, false);
}

bool rfid_text_path_is_valid(const char *text) {
  if (!text || !*text)
    return false;
  const char *part = text;
  if (*part == '/')
    ++part;
  while (*part) {
    const char *end = strchr(part, '/');
    size_t length = end ? (size_t)(end - part) : strlen(part);
    if (!length || (length == 1 && *part == '.') || (length == 2 && !memcmp(part, "..", length)) ||
        !valid_characters((const uint8_t *)part, length, false))
      return false;
    if (!end)
      break;
    part = end + 1;
  }
  return true;
}

bool rfid_text_report_is_valid(const char *text) {
  if (!text)
    return false;
  size_t length = strnlen(text, RFID_PROTOCOL_REPORT_SIZE);
  return length && length < RFID_PROTOCOL_REPORT_SIZE &&
         valid_characters((const uint8_t *)text, length, true);
}

bool rfid_text_entry_is_visible(const char *name,
                                bool is_folder,
                                bool include_folders,
                                size_t prefix_size) {
  if (!name)
    return false;
  size_t length = strnlen(name, RFID_FILE_NAME_SIZE);
  if (is_folder) {
    return include_folders && prefix_size < RFID_FILE_NAME_SIZE &&
           length < RFID_FILE_NAME_SIZE - prefix_size &&
           rfid_text_component_is_valid(name, length) && strcmp(name, ASSET_FOLDER) != 0;
  }
  if (!rfid_text_name_is_valid(name, false))
    return false;
  // Legacy files-only clients expect a lowercase extension.
  return include_folders ||
         strcmp(name + length - (sizeof(RFID_FILE_EXTENSION) - 1U), RFID_FILE_EXTENSION) == 0;
}

bool rfid_text_page_is_valid(const rfid_file_page_t *page, const char *folder, const char *after) {
  return page && !page->position && !page->cursor[0] && valid_entries(page, folder, after, false);
}

bool rfid_text_raw_page_is_valid(const rfid_file_page_t *page,
                                 const char *folder,
                                 const char *after) {
  return folder && page && !page->position && !page->cursor[0] &&
         valid_entries(page, folder, after, true);
}

bool rfid_text_location_is_valid(const rfid_file_page_t *page,
                                 const char *folder,
                                 const char *name) {
  return valid_location(page, folder, name, false);
}

bool rfid_text_raw_location_is_valid(const rfid_file_page_t *page,
                                     const char *folder,
                                     const char *name) {
  return valid_location(page, folder, name, true);
}

static bool
valid_location(const rfid_file_page_t *page, const char *folder, const char *name, bool is_raw) {
  if (!page || !folder || !name || strnlen(name, RFID_FILE_NAME_SIZE) >= RFID_FILE_NAME_SIZE ||
      page->position >= RFID_FILE_SCAN_MAX || !valid_entries(page, folder, page->cursor, is_raw)) {
    return false;
  }
  unsigned index = page->position % RFID_FILE_PAGE_SIZE;
  unsigned start = page->position - index;
  if (index >= page->count || strcmp(page->names[index], name) ||
      (page->has_more && page->count != RFID_FILE_PAGE_SIZE) ||
      start + page->count + page->has_more > RFID_FILE_SCAN_MAX)
    return false;
  if (!start)
    return !page->cursor[0];
  size_t prefix = folder[0] ? strlen(folder) + 1U : 0;
  return (is_raw ? rfid_text_raw_name_is_valid(page->cursor)
                 : rfid_text_entry_is_visible(page->cursor, false, true, prefix)) ||
         rfid_text_entry_is_visible(page->cursor, true, true, prefix);
}

static bool
valid_entries(const rfid_file_page_t *page, const char *folder, const char *after, bool is_raw) {
  if (page->count > RFID_FILE_PAGE_SIZE || (!page->count && page->has_more)) {
    return false;
  }
  size_t prefix = folder ? strnlen(folder, RFID_FILE_NAME_SIZE) : 0;
  if (prefix >= RFID_FILE_NAME_SIZE ||
      (after && strnlen(after, RFID_FILE_NAME_SIZE) >= RFID_FILE_NAME_SIZE))
    return false;
  if (prefix)
    prefix++;
  const char *previous = after;
  for (uint8_t i = 0; i < page->count; i++) {
    const char *name = page->names[i];
    if (is_raw && !page->is_folder[i]) {
      if (!rfid_text_raw_name_is_valid(name))
        return false;
    } else if (!rfid_text_entry_is_visible(name, page->is_folder[i], folder != NULL, prefix)) {
      return false;
    }
    if (previous && strcmp(name, previous) <= 0) {
      ESP_LOGD(TAG, "Library cursor did not advance at entry %u", (unsigned)i);
      return false;
    }
    previous = name;
  }
  return true;
}

static uint8_t fold_ascii(uint8_t byte) {
  return byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte;
}

static const char *fold_pair(const char *text) {
  for (size_t i = 0; i < sizeof(s_fat_case_pairs) / sizeof(s_fat_case_pairs[0]); i++) {
    if (!memcmp(s_fat_case_pairs[i], text, UTF8_PAIR_SIZE))
      return s_fat_case_pairs[i] + UTF8_PAIR_SIZE;
  }
  return text;
}

static bool valid_characters(const uint8_t *bytes, size_t length, bool is_report) {
  for (size_t i = 0; i < length;) {
    uint8_t first = bytes[i++];
    if (first <= ASCII_DELETE) {
      if (is_report && first == '\n')
        continue;
      if (first < ' ' || first == ASCII_DELETE)
        return false;
      if (!is_report && strchr(FORBIDDEN_CHARACTERS, first))
        return false;
      continue;
    }
    if (first < UTF8_MIN_TWO || first > UTF8_MAX_FOUR)
      return false;
    unsigned remaining = first < UTF8_MIN_THREE ? 1U : first < UTF8_MIN_FOUR ? 2U : 3U;
    if (length - i < remaining)
      return false;
    uint8_t second = bytes[i];
    if ((first == UTF8_MIN_THREE && second < UTF8_THREE_SECOND_MIN) ||
        (first == UTF8_SURROGATES && second >= UTF8_THREE_SECOND_MIN) ||
        (first == UTF8_MIN_FOUR && second < UTF8_FOUR_SECOND_MIN) ||
        (first == UTF8_MAX_FOUR && second >= UTF8_FOUR_SECOND_MIN))
      return false;
    for (unsigned n = 0; n < remaining; n++) {
      uint8_t next = bytes[i++];
      if (next < UTF8_FIRST_CONTINUATION || next > UTF8_LAST_CONTINUATION)
        return false;
    }
  }
  return true;
}
