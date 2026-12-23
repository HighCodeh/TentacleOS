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

#include "rfid_file.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sdkconfig.h"
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
#include "ff.h"
#endif

#include "led_control.h"
#include "rfid_favorites.h"
#include "rfid_text.h"
#include "storage_mkdir.h"
#include "vfs_sdcard.h"

#define DIRECTORY_SIZE          (sizeof(RFID_FILE_DIRECTORY) + RFID_FILE_NAME_SIZE)
#define PATH_SIZE               (DIRECTORY_SIZE + RFID_FILE_NAME_SIZE)
#define ARCHIVE_FOLDER_SIZE     (sizeof(RFID_FILE_ARCHIVE_DIRECTORY) + RFID_FILE_NAME_SIZE)
#define REPORT_PATH_SIZE        (ARCHIVE_FOLDER_SIZE + RFID_FILE_NAME_SIZE)
#define BACKUP_SUFFIX           ".bak"
#define TEMP_SUFFIX             ".tmp"
#define FAVORITE_INDEX          RFID_FILE_DIRECTORY "/.favorites"
#define FILE_BYTE_COLUMNS       3U
#define LEGACY_I40134_SIZE      3U
#define HEX_DIGITS_PER_BYTE     2U
#define BYTE_BITS               8U
#define NIBBLE_BITS             4U
#define FILE_MODE               0666
#define FOLDER_MODE             0777
#define MODIFIED_SIZE           sizeof("YYYY-MM-DD HH:MM:SS")
#define RAW_MAGIC               0x4C464952U
#define RAW_VERSION             1U
#define RAW_VERSION_OFFSET      4U
#define RAW_FREQUENCY_OFFSET    8U
#define RAW_DUTY_OFFSET         12U
#define RAW_LIMIT_OFFSET        16U
#define RAW_BLOCK_MAX           2048U
#define RAW_CHUNK_SIZE          512U
#define RAW_MIN_HZ              1.0f
#define RAW_MAX_HZ              1000000.0f
#define RAW_SCALE               1000U
#define RAW_PERCENT_DIVISOR     10U
#define RAW_ROUND               0.5f
#define RAW_MORE                0x80U
#define RAW_DIGIT               0x7FU
#define RAW_DIGIT_BITS          7U
#define RAW_FINAL_SHIFT         28U
#define RAW_FINAL_MAX           0x0FU
#define ASCII_DELETE            0x7FU
#define UTF8_FIRST_CONTINUATION 0x80U
#define UTF8_MIN_THREE          0xE0U
#define UTF8_MIN_FOUR           0xF0U
#define UTF8_TWO_PREFIX         0xC0U
#define UTF8_THREE_MIN          0x800U
#define UTF8_PAYLOAD_BITS       6U
#define UTF8_PAYLOAD_MASK       0x3FU

_Static_assert(RFID_FILE_SCAN_MAX <= UINT16_MAX, "RFID position must cover the scan limit");
_Static_assert(RFID_FILE_TEXT_MAX <= UINT16_MAX, "RFID inspection must cover every line");
_Static_assert(sizeof(float) == sizeof(uint32_t), "RAW header uses binary32");
_Static_assert((uint64_t)RFID_FILE_RAW_MAX *UINT32_MAX < UINT64_MAX / RAW_SCALE,
               "Scaled RAW totals must fit in 64 bits");

typedef struct {
  uint64_t high;
  uint64_t duration;
  uint32_t pairs;
  uint32_t warnings;
  uint32_t blocks;
  uint32_t hz;
  uint32_t duty;
} rfid_file_raw_totals_t;

typedef struct {
  const char *format;
  const char *issue;
  uint16_t position;
  uint16_t stored;
  uint16_t expected;
  uint16_t protocol_line;
  rfid_file_problem_code_t problem;
  bool is_loading;
} rfid_file_inspection_t;

typedef struct {
  bool is_edit;
  rfid_file_problem_t *out_problem;
} rfid_file_store_t;

typedef enum {
  RFID_SCAN_FILES,
  RFID_SCAN_BROWSE,
  RFID_SCAN_RAW,
  RFID_SCAN_LOCATE,
  RFID_SCAN_LOCATE_RAW,
  RFID_SCAN_COUNT
} rfid_file_scan_mode_t;

typedef struct {
  const char *folder;
  const char *name;
  rfid_file_scan_mode_t mode;
  rfid_file_cancel_cb_t is_cancelled;
} rfid_file_scan_t;

typedef struct rfid_file_folder {
  struct rfid_file_folder *next;
  char path[RFID_FILE_NAME_SIZE];
} rfid_file_folder_t;

static const char *TAG = "RFID_FILE";

static int inspect_entry(const char *path, struct stat *out_info);
static bool valid_name(const char *name);
static bool decode_entry(const char *source, char *out_name);
static bool decode_vfs(const char *source, char *out_name, size_t capacity);
static esp_err_t parse_record(const char *text,
                              size_t size,
                              rfid_protocol_record_t *out_record,
                              rfid_file_inspection_t *inspection);
static esp_err_t read_record(const char *path,
                             rfid_protocol_record_t *out_record,
                             rfid_file_inspection_t *inspection);
static esp_err_t open_record(const char *path,
                             rfid_protocol_record_t *out_record,
                             const rfid_protocol_record_t *replacement,
                             rfid_file_problem_t *out_problem);
static esp_err_t read_header(FILE *file,
                             rfid_file_raw_progress_t *progress,
                             rfid_file_raw_totals_t *out_totals,
                             uint32_t *out_limit);
static int describe_record(const rfid_file_inspection_t *inspection, char *out_text, size_t size);
static esp_err_t
analyze_raw_file(const char *path, rfid_file_raw_scan_t *scan, char *out_text, size_t capacity);
static esp_err_t
read_totals(FILE *file, rfid_file_raw_scan_t *scan, rfid_file_raw_totals_t *out_totals);
static uint32_t read_le32(const uint8_t *bytes);
static esp_err_t store_record(const char *folder,
                              const char *name,
                              const rfid_protocol_record_t *record,
                              rfid_file_store_t options);
static esp_err_t write_new(const char *path, const char *text, size_t length);
static esp_err_t
replace_checked(const char *path, const char *text, size_t length, bool keep_backup);
static esp_err_t check_regular(const char *path, size_t *out_size);
static esp_err_t check_absent(const char *path);
static esp_err_t encode_name(const char *name, char *out_bytes);
static esp_err_t build_path(const char *root, const char *folder, const char *name, char *out_path);
static esp_err_t folder_path(const char *folder, char *out_path);
static esp_err_t entry_path(const char *folder, const char *name, char *out_path);
static esp_err_t make_path(const char *folder, const char *name, bool is_report, char *out_path);
static esp_err_t begin_folder_io(char *path, bool is_directory);
static esp_err_t
begin_report_io(const char *folder, const char *name, bool is_archive, char *out_path);
static esp_err_t begin_path_io(const char *root, char *path, bool is_directory);
static esp_err_t check_ancestors(const char *root, char *path, bool is_directory);
static esp_err_t
resolve_favorite(char *path, const char *name, rfid_file_cancel_cb_t is_cancelled, char *out_name);
static esp_err_t
read_favorites(bool create, rfid_favorites_catalog_t **out_catalog, bool *out_exists);
static esp_err_t write_favorites(rfid_favorites_catalog_t *catalog, bool exists, bool keep_backup);
static esp_err_t change_file(const char *source,
                             const char *target,
                             const char *folder,
                             const char *name,
                             const char *new_folder,
                             const char *new_name);
static esp_err_t change_in_folder(const char *folder, const char *name, const char *destination);
static void finish_favorites(bool commit);
static esp_err_t scan_folder(const rfid_file_scan_t *scan, rfid_file_page_t *out_page);
static esp_err_t entry_type(const char *path, const struct dirent *entry, bool *out_folder);
static void insert_match(rfid_file_paths_t *paths, const char *folder, const char *name);
static void insert_entry(rfid_file_page_t *page, const char *name, bool is_folder, bool reverse);
static esp_err_t
finish_location(rfid_file_page_t *page, const rfid_file_page_t *before, const char *name);
static int hex_digit(char value);
static esp_err_t begin_io(void);
static esp_err_t directory_status(const char *directory);
static esp_err_t create_library(void);
static esp_err_t feedback(esp_err_t error, const char *action);

bool rfid_file_name_is_valid(const char *name, bool is_report) {
  return rfid_text_name_is_valid(name, is_report);
}

esp_err_t rfid_file_prepare_library(void) {
  esp_err_t error = begin_io();
  if (error != ESP_OK)
    return error;
  error = directory_status(RFID_FILE_DIRECTORY);
  if (error == ESP_ERR_NOT_FOUND)
    error = create_library();
  vfs_sdcard_release();
  return error;
}

esp_err_t rfid_file_check_name(const char *name, bool is_report) {
  char path[PATH_SIZE];
  return make_path("", name, is_report, path);
}

const char *rfid_file_relative_path(const char *path, bool *out_archive) {
  static const char *const roots[] = {RFID_FILE_DIRECTORY, RFID_FILE_ARCHIVE_DIRECTORY};
  const size_t mount = sizeof(RFID_FILE_VOLUME) - 1U;
  if (out_archive)
    *out_archive = false;
  if (!path || strncmp(path, RFID_FILE_VOLUME, mount))
    return NULL;
  // FatFS folds case after the case-sensitive mount.
  for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i) {
    size_t length = strlen(roots[i]);
    if (strncasecmp(path + mount, roots[i] + mount, length - mount) ||
        (path[length] && path[length] != '/'))
      continue;
    if (out_archive)
      *out_archive = i != 0;
    return path + length + (path[length] == '/');
  }
  return NULL;
}

esp_err_t rfid_file_path_to_vfs(char *path, size_t capacity) {
  if (!path || strnlen(path, capacity) == capacity)
    return ESP_ERR_INVALID_ARG;
  const char *relative = rfid_file_relative_path(path, NULL);
  if (!relative || *relative == '/' || (*relative && !rfid_text_path_is_valid(relative))) {
    return ESP_ERR_INVALID_ARG;
  }
  return encode_name(path, path);
}

esp_err_t rfid_file_from_vfs(const char *entry, char *out_text, size_t capacity) {
  if (!out_text || !capacity || entry == out_text)
    return ESP_ERR_INVALID_ARG;
  out_text[0] = '\0';
  if (!entry)
    return ESP_ERR_INVALID_ARG;
  if (!decode_vfs(entry, out_text, capacity)) {
    out_text[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  const char *relative = rfid_file_relative_path(out_text, NULL);
  if (relative ? (*relative && (*relative == '/' || !rfid_text_path_is_valid(relative)))
               : !rfid_text_path_is_valid(out_text)) {
    out_text[0] = '\0';
    return ESP_ERR_INVALID_ARG;
  }
  return ESP_OK;
}

esp_err_t rfid_file_entry_name(const char *entry, char *out_name, size_t capacity) {
  if (out_name == NULL || !capacity)
    return ESP_ERR_INVALID_ARG;
  char name[RFID_FILE_NAME_SIZE];
  if (entry == NULL || !decode_entry(entry, name) ||
      (!valid_name(name) && !rfid_text_raw_name_is_valid(name))) {
    out_name[0] = '\0';
    return ESP_ERR_INVALID_ARG;
  }
  size_t length = strlen(name);
  if (length >= capacity) {
    out_name[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  memcpy(out_name, name, length + 1);
  return ESP_OK;
}

esp_err_t rfid_file_check_folder(const char *folder, const char *cursor) {
  char path[DIRECTORY_SIZE];
  esp_err_t error = folder_path(folder, path);
  if (error != ESP_OK || !cursor || !*cursor)
    return error;
  size_t length = strnlen(cursor, RFID_FILE_NAME_SIZE);
  if (!valid_name(cursor) && !rfid_text_component_is_valid(cursor, length)) {
    return ESP_ERR_INVALID_ARG;
  }
  return encode_name(cursor, path);
}

esp_err_t rfid_file_entry_folder(const char *entry, char *out_folder, size_t capacity) {
  if (out_folder == NULL || !capacity)
    return ESP_ERR_INVALID_ARG;
  char folder[RFID_FILE_NAME_SIZE];
  bool is_decoded = entry != NULL && decode_entry(entry, folder);
  out_folder[0] = 0;
  if (!is_decoded)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = rfid_file_check_folder(folder, NULL);
  if (error != ESP_OK)
    return error;
  size_t length = strlen(folder);
  if (length >= capacity)
    return ESP_ERR_INVALID_SIZE;
  memcpy(out_folder, folder, length + 1);
  return ESP_OK;
}

esp_err_t rfid_file_parse(const char *text, size_t size, rfid_protocol_record_t *out_record) {
  return parse_record(text, size, out_record, NULL);
}

static esp_err_t parse_record(const char *text,
                              size_t size,
                              rfid_protocol_record_t *out_record,
                              rfid_file_inspection_t *inspection) {
  if (out_record == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_record, 0, sizeof(*out_record));
  if (text == NULL || size == 0 || size > RFID_FILE_TEXT_MAX)
    return ESP_ERR_INVALID_ARG;
  const char *nul = memchr(text, '\0', size);
  if (nul) {
    if (inspection) {
      inspection->problem = RFID_FILE_PROBLEM_NUL;
      inspection->issue = "Embedded NUL";
      inspection->position = 1;
      for (const char *p = text; p < nul; p++) {
        if (*p == '\n')
          inspection->position++;
      }
    }
    return ESP_ERR_INVALID_ARG;
  }
  char *copy = heap_caps_malloc(size + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (copy == NULL) {
    ESP_LOGE(TAG, "Parser allocation failed");
    return ESP_ERR_NO_MEM;
  }
  memcpy(copy, text, size);
  copy[size] = '\0';
  bool has_type = false;
  uint16_t line_number = 0, version_line = 0, protocol_line = 0, data_line = 0;
  const char *issue = NULL;
  bool is_newer_version = false;
  bool is_unknown_type = false;
  bool is_legacy = false;
  bool is_loading = !inspection || inspection->is_loading;
  size_t data_size = 0;
  rfid_protocol_record_t record = {0};
  esp_err_t error = ESP_ERR_INVALID_RESPONSE;
  char *line = copy;
  while (*line) {
    line_number++;
    char *next = strchr(line, '\n');
    if (next)
      *next++ = '\0';
    size_t length = strlen(line);
    if (length && line[length - 1U] == '\r')
      line[--length] = '\0';
    if (*line && *line != '#') {
      issue = "Missing colon";
      char *colon = strchr(line, ':');
      if (colon == NULL)
        goto cleanup;
      *colon++ = '\0';
      while (*colon == ' ' || *colon == '\t')
        colon++;
      if (strcmp(line, "Filetype") == 0) {
        issue = has_type ? "Duplicate file type" : "Bad file type";
        if (has_type || strcmp(colon, "Flipper RFID key") != 0)
          goto cleanup;
        has_type = true;
      } else if (strcmp(line, "Version") == 0) {
        issue = version_line ? "Duplicate version" : "Bad version";
        if (version_line || !*colon || *colon == '0')
          goto cleanup;
        for (const char *digit = colon; *digit; digit++) {
          if (*digit < '0' || *digit > '9')
            goto cleanup;
        }
        is_newer_version = strcmp(colon, "1") != 0;
        version_line = line_number;
      } else if (strcmp(line, "Key type") == 0) {
        issue = protocol_line ? "Duplicate key type" : "Bad key type";
        if (protocol_line || !*colon)
          goto cleanup;
        esp_err_t lookup = rfid_protocol_find(colon, &record.protocol);
        if (lookup == ESP_ERR_NOT_FOUND) {
          is_unknown_type = true;
          is_legacy = strcmp(colon, "I40134") == 0;
        } else if (lookup != ESP_OK) {
          goto cleanup;
        }
        protocol_line = line_number;
      } else if (strcmp(line, "Data") == 0) {
        issue = "Duplicate payload";
        if (data_line)
          goto cleanup;
        data_line = line_number;
        issue = "Invalid hex";
        while (*colon) {
          if (colon[1] == '\0')
            goto cleanup;
          int high = hex_digit(colon[0]), low = hex_digit(colon[1]);
          if (high < 0 || low < 0)
            goto cleanup;
          // Metadata checks the whole field without populating a record.
          if (is_loading && data_size < sizeof(record.data)) {
            record.data[data_size] = (high << NIBBLE_BITS) | low;
          }
          data_size++;
          colon += HEX_DIGITS_PER_BYTE;
          if (*colon && *colon != ' ' && *colon != '\t')
            goto cleanup;
          while (*colon == ' ' || *colon == '\t')
            colon++;
        }
      } else {
        issue = "Unknown field";
        goto cleanup;
      }
    }
    if (!next)
      break;
    line = next;
  }
  line_number = 0;
  if (!has_type)
    issue = "Missing file type";
  else if (!version_line)
    issue = "Missing version";
  else if (!protocol_line)
    issue = "Missing key type";
  else if (!data_line)
    issue = "Missing payload";
  else
    issue = NULL;
  if (issue)
    goto cleanup;
  line_number = data_line;
  if (!data_size) {
    issue = "Empty payload";
    goto cleanup;
  }
  if (inspection)
    inspection->stored = (uint16_t)data_size;
  if (is_legacy && !is_newer_version) {
    bool is_complete = data_size == LEGACY_I40134_SIZE;
    if (inspection) {
      inspection->format =
          is_complete ? "Indala26\nLegacy I40134 converted" : "Legacy I40134\nInvalid length";
      inspection->problem = is_complete ? RFID_FILE_PROBLEM_NONE : RFID_FILE_PROBLEM_LEGACY_LENGTH;
      if (is_complete && is_loading)
        inspection->position = 0;
      if (!is_complete)
        inspection->expected = LEGACY_I40134_SIZE;
    }
    if (!is_complete)
      issue = "Wrong length";
    if (is_complete) {
      /* I40134 stored the 24-bit identifier before Indala26 became canonical. */
      record.protocol = RFID_PROTOCOL_INDALA26;
      record.length = rfid_protocol_info(record.protocol)->data_size;
      if (inspection)
        inspection->stored = record.length;
      memset(record.data + LEGACY_I40134_SIZE, 0, sizeof(record.data) - LEGACY_I40134_SIZE);
      if (is_loading)
        *out_record = record;
      error = ESP_OK;
    }
    goto cleanup;
  }
  if (is_newer_version || is_unknown_type) {
    if (data_size > sizeof(record.data)) {
      issue = "Payload too long";
      goto cleanup;
    }
    if (inspection) {
      inspection->format = is_newer_version ? "Unsupported version" : "Unknown protocol";
      inspection->position = is_newer_version ? version_line : protocol_line;
      inspection->problem =
          is_newer_version ? RFID_FILE_PROBLEM_VERSION : RFID_FILE_PROBLEM_PROTOCOL;
    }
    error = ESP_ERR_NOT_SUPPORTED;
    goto cleanup;
  }
  const rfid_protocol_info_t *info = rfid_protocol_info(record.protocol);
  if (!info || data_size != info->data_size || data_size > sizeof(record.data)) {
    if (inspection && info) {
      inspection->problem = RFID_FILE_PROBLEM_LENGTH;
      inspection->expected = info->data_size;
    }
    issue = "Wrong length";
    goto cleanup;
  }
  record.length = (uint8_t)data_size;
  if (rfid_protocol_validate(&record) != ESP_OK) {
    issue = "Invalid record";
    goto cleanup;
  }
  if (inspection) {
    inspection->format = info->name;
    inspection->protocol_line = protocol_line;
  }
  if (is_loading)
    *out_record = record;
  error = ESP_OK;
cleanup:
  if (inspection && issue) {
    if (!inspection->problem)
      inspection->problem = RFID_FILE_PROBLEM_SYNTAX;
    inspection->issue = issue;
    inspection->position = line_number;
  }
  free(copy);
  return error;
}

esp_err_t rfid_file_load(const char *name, rfid_protocol_record_t *out_record) {
  return rfid_file_load_in("", name, out_record);
}

esp_err_t
rfid_file_load_in(const char *folder, const char *name, rfid_protocol_record_t *out_record) {
  return rfid_file_load_checked(folder, name, out_record, NULL);
}

esp_err_t rfid_file_load_checked(const char *folder,
                                 const char *name,
                                 rfid_protocol_record_t *out_record,
                                 rfid_file_problem_t *out_problem) {
  if (out_problem)
    *out_problem = (rfid_file_problem_t){0};
  if (out_record == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_record, 0, sizeof(*out_record));
  char path[PATH_SIZE];
  esp_err_t error = make_path(folder, name, false, path);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(path, false);
  if (error != ESP_OK)
    return error;
  error = open_record(path, out_record, NULL, out_problem);
  vfs_sdcard_release();
  return error;
}

esp_err_t rfid_file_save(const char *name, const rfid_protocol_record_t *record) {
  return rfid_file_save_in("", name, record);
}

esp_err_t
rfid_file_save_in(const char *folder, const char *name, const rfid_protocol_record_t *record) {
  return store_record(folder, name, record, (rfid_file_store_t){0});
}

esp_err_t rfid_file_edit(const char *name, const rfid_protocol_record_t *record) {
  return rfid_file_edit_in("", name, record);
}

esp_err_t
rfid_file_edit_in(const char *folder, const char *name, const rfid_protocol_record_t *record) {
  return rfid_file_edit_checked(folder, name, record, NULL);
}

esp_err_t rfid_file_edit_checked(const char *folder,
                                 const char *name,
                                 const rfid_protocol_record_t *record,
                                 rfid_file_problem_t *out_problem) {
  if (out_problem)
    *out_problem = (rfid_file_problem_t){0};
  const rfid_file_store_t options = {.is_edit = true, .out_problem = out_problem};
  return store_record(folder, name, record, options);
}

esp_err_t rfid_file_rename(const char *name, const char *destination) {
  return rfid_file_rename_in("", name, destination);
}

esp_err_t rfid_file_rename_in(const char *folder, const char *name, const char *destination) {
  if (!valid_name(name) || !valid_name(destination))
    return ESP_ERR_INVALID_ARG;
  return change_in_folder(folder, name, destination);
}

esp_err_t rfid_file_create_folder(const char *folder) {
  if (!rfid_text_folder_is_writable(folder) || !*folder)
    return ESP_ERR_INVALID_ARG;
  char path[DIRECTORY_SIZE];
  esp_err_t error = folder_path(folder, path);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(path, false);
  if (error != ESP_OK)
    return error;
  error = check_absent(path);
  if (error == ESP_ERR_INVALID_STATE)
    error = RFID_FILE_ERR_NAME_IN_USE;
  if (error == ESP_OK && mkdir(path, FOLDER_MODE) != 0) {
    error = errno == EEXIST   ? RFID_FILE_ERR_NAME_IN_USE
            : errno == ENOENT ? ESP_ERR_NOT_FOUND
                              : ESP_FAIL;
  }
  if (error == ESP_OK) {
    struct stat info;
    if (inspect_entry(path, &info) || !S_ISDIR(info.st_mode))
      error = ESP_FAIL;
  }
  vfs_sdcard_release();
  return feedback(error, "Create folder");
}

esp_err_t rfid_file_move(const char *folder, const char *name, const char *destination) {
  if (!rfid_text_move_is_valid(folder, name, destination))
    return ESP_ERR_INVALID_ARG;
  char source[PATH_SIZE], target[PATH_SIZE];
  esp_err_t error = entry_path(folder, name, source);
  if (error == ESP_OK)
    error = entry_path(destination, name, target);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(source, false);
  if (error != ESP_OK)
    return error;
  error = check_ancestors(RFID_FILE_DIRECTORY, target, false);
  if (error == ESP_OK)
    error = change_file(source, target, folder, name, destination, name);
  vfs_sdcard_release();
  return feedback(error, "Move");
}

esp_err_t rfid_file_raw_rename(const char *folder, const char *name, const char *destination) {
  if (!rfid_text_raw_rename_is_valid(folder, name, destination))
    return ESP_ERR_INVALID_ARG;
  return change_in_folder(folder, name, destination);
}

esp_err_t rfid_file_raw_delete(const char *folder, const char *name) {
  if (!rfid_text_folder_is_writable(folder) || !rfid_text_raw_name_is_valid(name)) {
    return ESP_ERR_INVALID_ARG;
  }
  return change_in_folder(folder, name, NULL);
}

esp_err_t rfid_file_raw_save_in(const char *folder,
                                const char *name,
                                bool is_archive,
                                const lf_rfid_rmt_pulse_t *pulses,
                                size_t count) {
  if (!rfid_text_raw_name_is_valid(name) || !pulses || count < 2 || (count & 1U) ||
      count > LF_RFID_RMT_MAX_PULSES) {
    return ESP_ERR_INVALID_ARG;
  }
  const char *root = is_archive ? RFID_FILE_ARCHIVE_DIRECTORY : RFID_FILE_DIRECTORY;
  char path[REPORT_PATH_SIZE];
  esp_err_t error = build_path(root, folder, name, path);
  if (error != ESP_OK)
    return error;
  error = begin_io();
  if (error != ESP_OK)
    return error;
  if (directory_status(root) == ESP_ERR_NOT_FOUND) {
    error = storage_mkdir_recursive(root);
  } else {
    error = directory_status(root);
  }
  if (error == ESP_OK)
    error = check_ancestors(root, path, false);
  if (error != ESP_OK) {
    vfs_sdcard_release();
    return error;
  }
  int descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, FILE_MODE);
  if (descriptor < 0) {
    error = errno == EEXIST ? RFID_FILE_ERR_NAME_IN_USE : ESP_FAIL;
    vfs_sdcard_release();
    return error;
  }
  uint8_t header[RFID_FILE_RAW_HEADER_SIZE] = {0};
  float frequency = 125000.0f;
  float duty = 0.5f;
  uint32_t bits;
  memcpy(&bits, &frequency, sizeof(bits));
  for (unsigned i = 0; i < sizeof(bits); i++)
    header[RAW_FREQUENCY_OFFSET + i] = bits >> (BYTE_BITS * i);
  memcpy(&bits, &duty, sizeof(bits));
  for (unsigned i = 0; i < sizeof(bits); i++)
    header[RAW_DUTY_OFFSET + i] = bits >> (BYTE_BITS * i);
  for (unsigned i = 0; i < sizeof(RAW_MAGIC); i++) {
    header[i] = (uint8_t)(RAW_MAGIC >> (BYTE_BITS * i));
  }
  header[RAW_VERSION_OFFSET] = RAW_VERSION;
  header[RAW_LIMIT_OFFSET] = (uint8_t)RAW_BLOCK_MAX;
  header[RAW_LIMIT_OFFSET + 1U] = (uint8_t)(RAW_BLOCK_MAX >> BYTE_BITS);
  if (write(descriptor, header, sizeof(header)) != (ssize_t)sizeof(header))
    error = ESP_FAIL;
  uint8_t block[RAW_BLOCK_MAX];
  size_t index = 0;
  while (error == ESP_OK && index < count) {
    size_t used = 0;
    size_t start = index;
    while (index < count) {
      uint8_t encoded[sizeof(uint32_t) + 1U];
      size_t encoded_count = 0;
      for (unsigned pair = 0; pair < 2U; pair++) {
        uint32_t value = pulses[index + pair].duration_us;
        if (!value) {
          error = ESP_ERR_INVALID_ARG;
          break;
        }
        do {
          uint8_t byte = value & RAW_DIGIT;
          value >>= RAW_DIGIT_BITS;
          if (value)
            byte |= RAW_MORE;
          encoded[encoded_count++] = byte;
        } while (value && encoded_count < sizeof(encoded));
        if (!value && encoded_count == sizeof(encoded) &&
            (encoded[encoded_count - 1U] & RAW_MORE)) {
          error = ESP_ERR_INVALID_SIZE;
          break;
        }
      }
      if (error != ESP_OK)
        break;
      if (used && used + encoded_count > sizeof(block))
        break;
      if (encoded_count > sizeof(block) - used) {
        error = ESP_ERR_INVALID_SIZE;
        break;
      }
      memcpy(block + used, encoded, encoded_count);
      used += encoded_count;
      index += 2U;
    }
    if (error != ESP_OK)
      break;
    if (index == start || used > UINT32_MAX) {
      error = ESP_ERR_INVALID_SIZE;
      break;
    }
    uint32_t length = (uint32_t)used;
    uint8_t length_bytes[sizeof(length)];
    for (unsigned i = 0; i < sizeof(length); i++)
      length_bytes[i] = length >> (BYTE_BITS * i);
    if (write(descriptor, length_bytes, sizeof(length_bytes)) != (ssize_t)sizeof(length_bytes) ||
        write(descriptor, block, used) != (ssize_t)used) {
      error = ESP_FAIL;
    }
  }
  if (error == ESP_OK && fsync(descriptor) != 0)
    error = ESP_FAIL;
  if (close(descriptor) != 0)
    error = ESP_FAIL;
  if (error != ESP_OK && unlink(path) != 0)
    ESP_LOGE(TAG, "Failed to remove incomplete RAW file");
  vfs_sdcard_release();
  return feedback(error, "Save RAW capture");
}

esp_err_t rfid_file_raw_load_in(const char *folder,
                                const char *name,
                                bool is_archive,
                                lf_rfid_rmt_pulse_t *pulses,
                                size_t capacity,
                                size_t *out_count) {
  if (!rfid_text_raw_name_is_valid(name) || !pulses || !capacity || !out_count) {
    return ESP_ERR_INVALID_ARG;
  }
  *out_count = 0;
  char path[REPORT_PATH_SIZE];
  esp_err_t error = begin_report_io(folder, name, is_archive, path);
  if (error != ESP_OK)
    return error;
  struct stat info;
  if (inspect_entry(path, &info) != 0)
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  else if (!S_ISREG(info.st_mode) || info.st_size <= 0 ||
           (uintmax_t)info.st_size > RFID_FILE_RAW_MAX)
    error = ESP_ERR_INVALID_SIZE;
  FILE *file = error == ESP_OK ? fopen(path, "rb") : NULL;
  if (error == ESP_OK && !file)
    error = ESP_FAIL;
  rfid_file_raw_progress_t progress = {.size = error == ESP_OK ? (uint32_t)info.st_size : 0};
  rfid_file_raw_totals_t totals = {0};
  uint32_t limit = 0;
  if (error == ESP_OK)
    error = read_header(file, &progress, &totals, &limit);
  while (error == ESP_OK && progress.offset < progress.size) {
    if (progress.size - progress.offset < sizeof(uint32_t)) {
      error = ESP_ERR_INVALID_RESPONSE;
      break;
    }
    uint8_t length_bytes[sizeof(uint32_t)];
    if (fread(length_bytes, 1, sizeof(length_bytes), file) != sizeof(length_bytes)) {
      error = ESP_FAIL;
      break;
    }
    progress.offset += sizeof(length_bytes);
    uint32_t remaining = read_le32(length_bytes);
    if (!remaining || remaining > limit || remaining > progress.size - progress.offset) {
      error = ESP_ERR_INVALID_RESPONSE;
      break;
    }
    size_t block_count = 0;
    uint32_t value = 0;
    unsigned shift = 0;
    while (remaining && error == ESP_OK) {
      int byte = fgetc(file);
      if (byte == EOF) {
        error = ferror(file) ? ESP_FAIL : ESP_ERR_INVALID_RESPONSE;
        break;
      }
      remaining--;
      progress.offset++;
      uint8_t encoded = (uint8_t)byte;
      if (shift == RAW_FINAL_SHIFT && (encoded & RAW_DIGIT) > RAW_FINAL_MAX) {
        error = ESP_ERR_INVALID_RESPONSE;
        break;
      }
      value |= (uint32_t)(encoded & RAW_DIGIT) << shift;
      if (encoded & RAW_MORE) {
        shift += RAW_DIGIT_BITS;
        continue;
      }
      if (shift && !(encoded & RAW_DIGIT)) {
        error = ESP_ERR_INVALID_RESPONSE;
        break;
      }
      if (*out_count == capacity) {
        error = ESP_ERR_INVALID_SIZE;
        break;
      }
      pulses[*out_count] =
          (lf_rfid_rmt_pulse_t){.duration_us = value, .level = (*out_count & 1U) == 0};
      (*out_count)++;
      block_count++;
      value = 0;
      shift = 0;
    }
    if (error == ESP_OK && (shift || (block_count & 1U)))
      error = ESP_ERR_INVALID_RESPONSE;
  }
  if (error == ESP_OK && fgetc(file) != EOF)
    error = ESP_ERR_INVALID_RESPONSE;
  if (file && fclose(file) != 0)
    error = ESP_FAIL;
  vfs_sdcard_release();
  if (error != ESP_OK)
    *out_count = 0;
  return error;
}

esp_err_t rfid_file_favorites(const rfid_file_favorite_query_t *query,
                              const char *folder,
                              const char *name,
                              rfid_file_cancel_cb_t is_cancelled,
                              rfid_file_favorites_t *out_favorites) {
  if (!out_favorites)
    return ESP_ERR_INVALID_ARG;
  memset(out_favorites, 0, sizeof(*out_favorites));
  if (!rfid_text_favorite_query_is_valid(query, folder, name))
    return ESP_ERR_INVALID_ARG;
  char path[PATH_SIZE], basename[RFID_FILE_NAME_SIZE];
  bool is_pin = query->action == RFID_FAVORITE_PIN;
  bool is_list = query->action == RFID_FAVORITE_LIST;
  bool exists = false, changed = false;
  rfid_favorites_catalog_t *catalog = NULL;
  esp_err_t error = is_pin ? entry_path(folder, name, path) : ESP_OK;
  if (error != ESP_OK)
    return error;
  error = begin_io();
  if (error != ESP_OK)
    return error;
  error = directory_status(RFID_FILE_DIRECTORY);
  if (error == ESP_ERR_NOT_FOUND && is_list && !query->page) {
    error = ESP_OK;
    goto cleanup;
  }
  if (error != ESP_OK)
    goto cleanup;
  if (is_pin) {
    error = check_ancestors(RFID_FILE_DIRECTORY, path, false);
    if (error == ESP_OK)
      error = check_regular(path, NULL);
    if (error == ESP_OK)
      error = resolve_favorite(path, name, is_cancelled, basename);
    if (error != ESP_OK)
      goto cleanup;
    name = basename;
  }
  error = read_favorites(is_pin, &catalog, &exists);
  if (error != ESP_OK)
    goto cleanup;
  if (!catalog) {
    if (!is_list || query->page)
      error = ESP_ERR_NOT_FOUND;
    goto cleanup;
  }
  error = rfid_favorites_apply(catalog, query, folder, name, &changed, out_favorites);
  if (error == ESP_OK && changed && is_cancelled && is_cancelled(0))
    error = ESP_ERR_NOT_FINISHED;
  if (error == ESP_OK && changed)
    error = write_favorites(catalog, exists, false);

cleanup:
  free(catalog);
  vfs_sdcard_release();
  if (error != ESP_OK)
    memset(out_favorites, 0, sizeof(*out_favorites));
  return is_list || error == ESP_ERR_NOT_FINISHED ? error : feedback(error, "Favorites");
}

esp_err_t rfid_file_check_report_destination(const char *name) {
  char path[PATH_SIZE];
  esp_err_t error = make_path("", name, true, path);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(path, false);
  if (error != ESP_OK)
    return error;
  error = check_absent(path);
  vfs_sdcard_release();
  return error == ESP_ERR_INVALID_STATE ? RFID_FILE_ERR_REPORT_IN_USE : error;
}

esp_err_t rfid_file_save_report(const char *name, const char *text) {
  if (text == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t length = strnlen(text, RFID_PROTOCOL_REPORT_SIZE);
  if (length == 0 || length >= RFID_PROTOCOL_REPORT_SIZE)
    return ESP_ERR_INVALID_SIZE;
  if (!rfid_text_report_is_valid(text))
    return ESP_ERR_INVALID_RESPONSE;
  char path[PATH_SIZE];
  esp_err_t error = make_path("", name, true, path);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(path, false);
  if (error != ESP_OK)
    return error;
  error = create_library();
  if (error == ESP_OK) {
    error = check_absent(path);
    if (error == ESP_OK)
      error = write_new(path, text, length);
    if (error == ESP_ERR_INVALID_STATE)
      error = RFID_FILE_ERR_REPORT_IN_USE;
  }
  vfs_sdcard_release();
  return feedback(error, "Save signal report");
}

esp_err_t rfid_file_delete(const char *name) {
  return rfid_file_delete_in("", name);
}

esp_err_t rfid_file_delete_in(const char *folder, const char *name) {
  if (!valid_name(name))
    return ESP_ERR_INVALID_ARG;
  return change_in_folder(folder, name, NULL);
}

esp_err_t rfid_file_list(const char *after_name, rfid_file_page_t *out_page) {
  return rfid_file_list_controlled(after_name, NULL, out_page);
}

esp_err_t rfid_file_list_controlled(const char *after_name,
                                    rfid_file_cancel_cb_t is_cancelled,
                                    rfid_file_page_t *out_page) {
  const rfid_file_scan_t scan = {"", after_name, RFID_SCAN_FILES, is_cancelled};
  return scan_folder(&scan, out_page);
}

esp_err_t rfid_file_browse(const char *folder,
                           const char *after_name,
                           rfid_file_cancel_cb_t is_cancelled,
                           rfid_file_page_t *out_page) {
  const rfid_file_scan_t scan = {folder, after_name, RFID_SCAN_BROWSE, is_cancelled};
  return scan_folder(&scan, out_page);
}

esp_err_t rfid_file_browse_raw(const char *folder,
                               const char *after_name,
                               rfid_file_cancel_cb_t is_cancelled,
                               rfid_file_page_t *out_page) {
  const rfid_file_scan_t scan = {folder, after_name, RFID_SCAN_RAW, is_cancelled};
  return scan_folder(&scan, out_page);
}

esp_err_t rfid_file_analyze_raw(const char *folder,
                                const char *name,
                                bool is_archive,
                                rfid_file_raw_scan_t *scan,
                                char *out_report) {
  rfid_file_raw_scan_t local = {0};
  if (!scan)
    scan = &local;
  scan->progress = (rfid_file_raw_progress_t){0};
  if (!out_report)
    return ESP_ERR_INVALID_ARG;
  out_report[0] = '\0';
  if (!rfid_text_raw_name_is_valid(name))
    return ESP_ERR_INVALID_ARG;
  char part_name[RFID_FILE_NAME_SIZE];
  char path[REPORT_PATH_SIZE];
  if (scan->is_pair && rfid_text_raw_part_name(name, RFID_RAW_PART_ASK, part_name) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = begin_report_io(folder, scan->is_pair ? part_name : name, is_archive, path);
  if (error != ESP_OK)
    return error;
  if (scan->is_pair)
    scan->progress.part = RFID_RAW_PART_ASK;
  error = analyze_raw_file(path, scan, out_report, RFID_PROTOCOL_REPORT_SIZE);
  if (error == ESP_OK && scan->is_pair) {
    // Keep the same mount lease across the two reads. Only one file is ever open.
    scan->progress = (rfid_file_raw_progress_t){.part = RFID_RAW_PART_PSK};
    const char *root = is_archive ? RFID_FILE_ARCHIVE_DIRECTORY : RFID_FILE_DIRECTORY;
    error = rfid_text_raw_part_name(name, RFID_RAW_PART_PSK, part_name);
    if (error == ESP_OK)
      error = build_path(root, folder, part_name, path);
    if (error == ESP_OK)
      error = check_ancestors(root, path, false);
    if (error == ESP_OK) {
      size_t used = strlen(out_report);
      error = analyze_raw_file(path, scan, out_report + used, RFID_PROTOCOL_REPORT_SIZE - used);
    }
  }
  vfs_sdcard_release();
  if (error != ESP_OK) {
    out_report[0] = '\0';
    if (error != ESP_ERR_INVALID_RESPONSE && error != ESP_ERR_NOT_SUPPORTED) {
      rfid_file_raw_part_t part = scan->progress.part;
      if (error == ESP_ERR_NOT_FINISHED)
        part = RFID_RAW_PART_NONE;
      scan->progress = (rfid_file_raw_progress_t){.part = part};
    }
  }
  return error;
}

static esp_err_t
analyze_raw_file(const char *path, rfid_file_raw_scan_t *scan, char *out_text, size_t capacity) {
  esp_err_t error;
  FILE *file = NULL;
  struct stat info;
  rfid_file_raw_totals_t totals = {0};
  if (inspect_entry(path, &info) != 0) {
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    goto cleanup;
  }
  if (!S_ISREG(info.st_mode)) {
    error = ESP_ERR_INVALID_ARG;
    goto cleanup;
  }
  if (info.st_size <= 0 || (uintmax_t)info.st_size > RFID_FILE_RAW_MAX) {
    error = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }
  file = fopen(path, "rb");
  if (!file) {
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    goto cleanup;
  }
  scan->progress.size = (uint32_t)info.st_size;
  error = read_totals(file, scan, &totals);
cleanup:
  if (file && fclose(file) != 0)
    error = ESP_FAIL;
  if (error != ESP_OK)
    return error;
  uint32_t ratio =
      totals.duration
          ? (uint32_t)((totals.high * RAW_SCALE + totals.duration / 2U) / totals.duration)
          : 0;
  char average[16] = "Unavailable";
  if (totals.duration) {
    snprintf(average,
             sizeof(average),
             "%lu.%lu%%",
             (unsigned long)(ratio / RAW_PERCENT_DIVISOR),
             (unsigned long)(ratio % RAW_PERCENT_DIVISOR));
  }
  const char *heading = "";
  if (scan->progress.part == RFID_RAW_PART_ASK)
    heading = "ASK (.ask.raw)\n";
  if (scan->progress.part == RFID_RAW_PART_PSK)
    heading = "\nPSK (.psk.raw)\n";
  int length =
      snprintf(out_text,
               capacity,
               "%sCarrier  %lu Hz\nDuty  %lu.%lu%%\nBlocks  %lu\nPairs  %lu\nWarnings  %lu\n"
               "Valid high  %llu us\nValid total  %llu us\nHigh share  %s",
               heading,
               (unsigned long)totals.hz,
               (unsigned long)(totals.duty / RAW_PERCENT_DIVISOR),
               (unsigned long)(totals.duty % RAW_PERCENT_DIVISOR),
               (unsigned long)totals.blocks,
               (unsigned long)totals.pairs,
               (unsigned long)totals.warnings,
               (unsigned long long)totals.high,
               (unsigned long long)totals.duration,
               average);
  return length > 0 && (size_t)length < capacity ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t
rfid_file_describe(const char *folder, const char *name, bool is_archive, char *out_report) {
  if (!out_report)
    return ESP_ERR_INVALID_ARG;
  out_report[0] = '\0';
  bool is_raw = rfid_text_raw_name_is_valid(name);
  if (!is_raw && !valid_name(name))
    return ESP_ERR_INVALID_ARG;
  char path[REPORT_PATH_SIZE];
  esp_err_t error = begin_report_io(folder, name, is_archive, path);
  if (error != ESP_OK)
    return error;
  struct stat info = {0};
  rfid_file_inspection_t inspection = {.format = "Malformed"};
  rfid_file_raw_totals_t header = {0};
  uint32_t limit = 0;
  if (inspect_entry(path, &info) != 0) {
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  } else if (!S_ISREG(info.st_mode)) {
    error = ESP_ERR_INVALID_ARG;
  } else if (info.st_size < 0) {
    error = ESP_ERR_INVALID_SIZE;
  } else if (!info.st_size) {
    inspection.format = "Empty";
  } else if ((uintmax_t)info.st_size > (is_raw ? RFID_FILE_RAW_MAX : RFID_FILE_TEXT_MAX)) {
    inspection.format = "Over size limit";
  } else if (is_raw) {
    FILE *file = fopen(path, "rb");
    if (!file) {
      error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    } else {
      rfid_file_raw_progress_t progress = {.size = (uint32_t)info.st_size};
      error = read_header(file, &progress, &header, &limit);
      inspection.issue = rfid_text_raw_issue(progress.issue);
      inspection.position = (uint16_t)progress.offset;
      if (fclose(file) != 0)
        error = ESP_FAIL;
      if (error == ESP_OK)
        inspection.format = "RAW v1";
      if (error == ESP_ERR_NOT_SUPPORTED)
        inspection.format = "Unsupported version";
      if (error == ESP_ERR_NOT_SUPPORTED || error == ESP_ERR_INVALID_RESPONSE)
        error = ESP_OK;
    }
  } else {
    rfid_protocol_record_t record = {0};
    error = read_record(path, &record, &inspection);
    if (error == ESP_ERR_NOT_SUPPORTED || error == ESP_ERR_INVALID_RESPONSE)
      error = ESP_OK;
  }
  vfs_sdcard_release();
  if (error != ESP_OK)
    return error;
  char modified[MODIFIED_SIZE];
  struct tm local;
  time_t timestamp = info.st_mtime;
  if (timestamp <= 0 || !localtime_r(&timestamp, &local) ||
      !strftime(modified, sizeof(modified), "%Y-%m-%d %H:%M:%S", &local)) {
    strcpy(modified, "Unavailable");
  }
  int length = snprintf(out_report,
                        RFID_PROTOCOL_REPORT_SIZE,
                        "%s  %s\nSize  %llu bytes\nModified\n%s",
                        is_raw ? "Header" : "RFID",
                        inspection.format,
                        (unsigned long long)info.st_size,
                        modified);
  if (length <= 0 || (size_t)length >= RFID_PROTOCOL_REPORT_SIZE) {
    out_report[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  char *detail = out_report + length;
  size_t capacity = RFID_PROTOCOL_REPORT_SIZE - length;
  if (!is_raw) {
    length = describe_record(&inspection, detail, capacity);
  } else if (inspection.issue) {
    length = snprintf(detail,
                      capacity,
                      "\nIssue  %s\nOffset  %u bytes",
                      inspection.issue,
                      (unsigned)inspection.position);
  } else if (limit) {
    size_t body = (size_t)info.st_size - RFID_FILE_RAW_HEADER_SIZE;
    const char *state = !body                                 ? "Missing"
                        : body < RFID_FILE_RAW_MIN_BLOCK_SIZE ? "Too short"
                                                              : "Not checked";
    length = snprintf(detail,
                      capacity,
                      "\nCarrier  %lu Hz\nDuty  %lu.%lu%%\nBlock limit  %lu bytes\nBody  %s",
                      (unsigned long)header.hz,
                      (unsigned long)(header.duty / RAW_PERCENT_DIVISOR),
                      (unsigned long)(header.duty % RAW_PERCENT_DIVISOR),
                      (unsigned long)limit,
                      state);
  } else {
    return ESP_OK;
  }
  if (length < 0 || (size_t)length >= capacity) {
    out_report[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

esp_err_t rfid_file_search(const char *query,
                           const char *after_folder,
                           const char *after_name,
                           bool is_archive,
                           rfid_file_cancel_cb_t is_cancelled,
                           rfid_file_paths_t *out_paths) {
  if (!out_paths)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = ESP_ERR_INVALID_ARG;
  rfid_file_paths_t *matches = NULL;
  rfid_file_folder_t *pending = NULL;
  bool has_lease = false;
  char folder[RFID_FILE_NAME_SIZE] = {0};
  uint32_t scanned = 0;
  uint32_t checks = 0;
  const char *root = is_archive ? RFID_FILE_ARCHIVE_DIRECTORY : RFID_FILE_DIRECTORY;
  if (!rfid_text_search_is_valid(query, after_folder, after_name) ||
      (is_archive && !rfid_text_folder_is_writable(after_folder)))
    goto cleanup;
  error = rfid_file_check_folder(after_folder, after_name);
  if (error != ESP_OK)
    goto cleanup;
  // The exclusive cursor can point into the caller's previous page.
  matches = heap_caps_malloc(sizeof(*matches), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!matches) {
    ESP_LOGE(TAG, "Cannot allocate search results");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  memset(matches, 0, sizeof(*matches));
  error = begin_io();
  if (error != ESP_OK)
    goto cleanup;
  has_lease = true;
  error = directory_status(root);
  if (!is_archive && error == ESP_ERR_NOT_FOUND) {
    error = ESP_OK;
    goto cleanup;
  }
  if (error != ESP_OK)
    goto cleanup;
  for (;;) {
    char path[ARCHIVE_FOLDER_SIZE];
    error = build_path(root, folder, NULL, path);
    if (error != ESP_OK)
      break;
    DIR *directory = opendir(path);
    if (!directory) {
      error = ESP_FAIL;
      break;
    }
    size_t prefix = folder[0] ? strlen(folder) + 1U : 0;
    int order = strcmp(folder, after_folder);
    for (;;) {
      if (is_cancelled && is_cancelled(checks++)) {
        error = ESP_ERR_NOT_FINISHED;
        break;
      }
      errno = 0;
      struct dirent *entry = readdir(directory);
      if (!entry) {
        if (errno)
          error = ESP_FAIL;
        break;
      }
      if (++scanned > RFID_FILE_SCAN_MAX) {
        error = ESP_ERR_INVALID_SIZE;
        break;
      }
      char name[RFID_FILE_NAME_SIZE];
      if (!decode_entry(entry->d_name, name))
        continue;
      bool is_visible = rfid_text_entry_is_visible(name, true, true, prefix) &&
                        (!is_archive || rfid_text_folder_is_writable(name));
      bool is_match = order >= 0 && (order || strcmp(name, after_name) > 0) &&
                      rfid_text_file_is_valid(name) && rfid_text_matches(name, query);
      if (!is_match && !is_visible)
        continue;
      bool is_folder;
      error = entry_type(path, entry, &is_folder);
      if (error == ESP_ERR_NOT_SUPPORTED) {
        error = ESP_OK;
        continue;
      }
      if (error != ESP_OK)
        break;
      if (is_folder && is_visible) {
        // Only one VFS directory is open, regardless of the depth of the tree.
        rfid_file_folder_t *child =
            heap_caps_malloc(sizeof(*child), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!child) {
          ESP_LOGE(TAG, "Cannot queue search folder");
          error = ESP_ERR_NO_MEM;
          break;
        }
        if (prefix) {
          memcpy(child->path, folder, prefix - 1U);
          child->path[prefix - 1U] = '/';
        }
        strcpy(child->path + prefix, name);
        child->next = pending;
        pending = child;
      } else if (!is_folder && is_match) {
        insert_match(matches, folder, name);
      }
    }
    if (closedir(directory) != 0)
      error = ESP_FAIL;
    if (error != ESP_OK || !pending)
      break;
    rfid_file_folder_t *next = pending;
    strcpy(folder, next->path);
    pending = next->next;
    free(next);
  }
cleanup:
  if (has_lease)
    vfs_sdcard_release();
  while (pending) {
    rfid_file_folder_t *next = pending->next;
    free(pending);
    pending = next;
  }
  if (error == ESP_OK)
    *out_paths = *matches;
  else
    memset(out_paths, 0, sizeof(*out_paths));
  free(matches);
  return error;
}

esp_err_t rfid_file_locate(const char *folder,
                           const char *name,
                           rfid_file_cancel_cb_t is_cancelled,
                           rfid_file_page_t *out_page) {
  const rfid_file_scan_t scan = {folder, name, RFID_SCAN_LOCATE, is_cancelled};
  return scan_folder(&scan, out_page);
}

esp_err_t rfid_file_locate_raw(const char *folder,
                               const char *name,
                               rfid_file_cancel_cb_t is_cancelled,
                               rfid_file_page_t *out_page) {
  const rfid_file_scan_t scan = {folder, name, RFID_SCAN_LOCATE_RAW, is_cancelled};
  return scan_folder(&scan, out_page);
}

static esp_err_t entry_type(const char *path, const struct dirent *entry, bool *out_folder) {
  // FatFS normally supplies the type. The host filesystem may require a separate lookup.
  if (entry->d_type == DT_UNKNOWN) {
    char child[REPORT_PATH_SIZE];
    int size = snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
    if (size <= 0 || (size_t)size >= sizeof(child))
      return ESP_ERR_NOT_SUPPORTED;
    struct stat info;
    if (inspect_entry(child, &info) != 0)
      return ESP_FAIL;
    *out_folder = S_ISDIR(info.st_mode);
    if (!*out_folder && !S_ISREG(info.st_mode))
      return ESP_ERR_NOT_SUPPORTED;
  } else {
    *out_folder = entry->d_type == DT_DIR;
    if (!*out_folder && entry->d_type != DT_REG)
      return ESP_ERR_NOT_SUPPORTED;
  }
  return ESP_OK;
}

static void insert_match(rfid_file_paths_t *paths, const char *folder, const char *name) {
  unsigned index = 0;
  while (index < paths->count) {
    rfid_file_path_t *entry = &paths->entries[index];
    int order = strcmp(entry->folder, folder);
    if (order > 0 || (!order && strcmp(entry->name, name) >= 0))
      break;
    index++;
  }
  if (paths->count == RFID_FILE_PATH_PAGE_SIZE)
    paths->has_more = true;
  if (index == RFID_FILE_PATH_PAGE_SIZE)
    return;
  if (paths->count < RFID_FILE_PATH_PAGE_SIZE)
    paths->count++;
  for (unsigned slot = paths->count - 1U; slot > index; slot--) {
    paths->entries[slot] = paths->entries[slot - 1U];
  }
  strcpy(paths->entries[index].folder, folder);
  strcpy(paths->entries[index].name, name);
}

static esp_err_t scan_folder(const rfid_file_scan_t *scan, rfid_file_page_t *out_page) {
  if (!out_page)
    return ESP_ERR_INVALID_ARG;
  const char *folder = scan->folder;
  const char *after_name = scan->name;
  bool include_folders = scan->mode != RFID_SCAN_FILES;
  bool locate = scan->mode == RFID_SCAN_LOCATE || scan->mode == RFID_SCAN_LOCATE_RAW;
  bool is_raw = scan->mode == RFID_SCAN_RAW || scan->mode == RFID_SCAN_LOCATE_RAW;
  rfid_file_page_t *before = NULL;
  DIR *directory = NULL;
  bool has_lease = false;
  char path[DIRECTORY_SIZE];
  esp_err_t error = folder_path(folder, path);
  if (error == ESP_OK) {
    if (!after_name || (locate && !*after_name)) {
      error = ESP_ERR_INVALID_ARG;
    } else if (*after_name && !valid_name(after_name)) {
      size_t length = strnlen(after_name, RFID_FILE_NAME_SIZE);
      if (!include_folders || !rfid_text_component_is_valid(after_name, length)) {
        error = ESP_ERR_INVALID_ARG;
      }
    }
  }
  if (error != ESP_OK) {
    memset(out_page, 0, sizeof(*out_page));
    return error;
  }
  // Either input can refer to an entry in the page being replaced.
  const size_t prefix_size = folder[0] ? strlen(folder) + 1U : 0;
  char cursor[RFID_FILE_NAME_SIZE];
  strcpy(cursor, after_name);
  memset(out_page, 0, sizeof(*out_page));
  if (locate) {
    before = heap_caps_malloc(sizeof(*before), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!before) {
      ESP_LOGE(TAG, "Cannot allocate RFID lookup page");
      error = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    memset(before, 0, sizeof(*before));
  }
  error = begin_folder_io(path, true);
  if (error != ESP_OK)
    goto cleanup;
  has_lease = true;
  directory = opendir(path);
  if (directory == NULL) {
    // FatFS also maps a regular file in the directory's place to ENOENT.
    error = errno == ENOENT && !prefix_size ? check_absent(RFID_FILE_DIRECTORY) : ESP_FAIL;
    if (locate && error == ESP_OK)
      error = ESP_ERR_NOT_FOUND;
    goto cleanup;
  }
  unsigned scanned = 0;
  for (;;) {
    if (scan->is_cancelled && scan->is_cancelled(scanned)) {
      error = ESP_ERR_NOT_FINISHED;
      break;
    }
    errno = 0;
    struct dirent *entry = readdir(directory);
    if (entry == NULL) {
      if (errno != 0)
        error = ESP_FAIL;
      break;
    }
    if (++scanned > RFID_FILE_SCAN_MAX) {
      error = ESP_ERR_INVALID_SIZE;
      break;
    }
    bool is_folder;
    char name[RFID_FILE_NAME_SIZE];
    if (!decode_entry(entry->d_name, name))
      continue;
    int order = strcmp(name, cursor);
    if (!locate && order <= 0)
      continue;
    bool is_file_name = is_raw
                            ? rfid_text_raw_name_is_valid(name)
                            : rfid_text_entry_is_visible(name, false, include_folders, prefix_size);
    bool can_enter = rfid_text_entry_is_visible(name, true, include_folders, prefix_size);
    if (!can_enter && !is_file_name)
      continue;
    error = entry_type(path, entry, &is_folder);
    if (error == ESP_ERR_NOT_SUPPORTED) {
      error = ESP_OK;
      continue;
    }
    if (error != ESP_OK)
      break;
    if (is_folder ? !can_enter : !is_file_name)
      continue;
    if (order < 0) {
      out_page->position++;
      insert_entry(before, name, is_folder, true);
    } else {
      insert_entry(out_page, name, is_folder, false);
    }
  }
  if (error == ESP_OK && locate)
    error = finish_location(out_page, before, cursor);

cleanup:
  if (directory && closedir(directory) != 0)
    error = ESP_FAIL;
  if (has_lease)
    vfs_sdcard_release();
  free(before);
  if (error != ESP_OK)
    memset(out_page, 0, sizeof(*out_page));
  return error;
}

static void insert_entry(rfid_file_page_t *page, const char *name, bool is_folder, bool reverse) {
  unsigned index = 0;
  while (index < page->count) {
    int order = strcmp(page->names[index], name);
    if (reverse ? order <= 0 : order >= 0)
      break;
    ++index;
  }
  if (page->count == RFID_FILE_PAGE_SIZE)
    page->has_more = true;
  if (index == RFID_FILE_PAGE_SIZE)
    return;
  if (page->count < RFID_FILE_PAGE_SIZE)
    page->count++;
  for (unsigned slot = page->count - 1U; slot > index; slot--) {
    page->is_folder[slot] = page->is_folder[slot - 1U];
    memcpy(page->names[slot], page->names[slot - 1U], RFID_FILE_NAME_SIZE);
  }
  page->is_folder[index] = is_folder;
  strcpy(page->names[index], name);
}

static esp_err_t
finish_location(rfid_file_page_t *page, const rfid_file_page_t *before, const char *name) {
  if (!page->count || strcmp(page->names[0], name))
    return ESP_ERR_NOT_FOUND;
  // Only the nearest eight predecessors matter, regardless of directory size or iteration order.
  unsigned offset = page->position % RFID_FILE_PAGE_SIZE;
  if (page->position >= RFID_FILE_PAGE_SIZE)
    strcpy(page->cursor, before->names[offset]);
  if (page->count + offset > RFID_FILE_PAGE_SIZE) {
    page->has_more = true;
    page->count = RFID_FILE_PAGE_SIZE - offset;
  }
  if (offset) {
    memmove(page->names + offset, page->names, page->count * sizeof(page->names[0]));
    memmove(page->is_folder + offset, page->is_folder, page->count * sizeof(page->is_folder[0]));
    for (unsigned i = 0; i < offset; i++) {
      unsigned source = offset - i - 1U;
      strcpy(page->names[i], before->names[source]);
      page->is_folder[i] = before->is_folder[source];
    }
    page->count += offset;
  }
  return ESP_OK;
}

static uint32_t read_le32(const uint8_t *bytes) {
  uint32_t value = 0;
  for (unsigned i = 0; i < sizeof(value); i++)
    value |= (uint32_t)bytes[i] << (BYTE_BITS * i);
  return value;
}

static int describe_record(const rfid_file_inspection_t *inspection, char *out_text, size_t size) {
  if (inspection->expected) {
    return snprintf(out_text,
                    size,
                    "\nIssue  %s\nLine  %u\nStored  %u bytes\nExpected  %u bytes",
                    inspection->issue,
                    (unsigned)inspection->position,
                    (unsigned)inspection->stored,
                    (unsigned)inspection->expected);
  }
  if (inspection->issue) {
    if (!inspection->position)
      return snprintf(out_text, size, "\nIssue  %s", inspection->issue);
    return snprintf(
        out_text, size, "\nIssue  %s\nLine  %u", inspection->issue, (unsigned)inspection->position);
  }
  if (inspection->position) {
    return snprintf(out_text, size, "\nLine  %u", (unsigned)inspection->position);
  }
  if (inspection->stored) {
    return snprintf(out_text, size, "\nVersion  1\nStored  %u bytes", (unsigned)inspection->stored);
  }
  return 0;
}

static esp_err_t read_header(FILE *file,
                             rfid_file_raw_progress_t *progress,
                             rfid_file_raw_totals_t *out_totals,
                             uint32_t *out_limit) {
  uint8_t header[RFID_FILE_RAW_HEADER_SIZE];
  if (progress->size < sizeof(header)) {
    progress->offset = progress->size;
    progress->issue = RFID_RAW_ISSUE_SHORT_HEADER;
    return ESP_ERR_INVALID_RESPONSE;
  }
  if (fread(header, 1, sizeof(header), file) != sizeof(header) || ferror(file))
    return ESP_FAIL;
  if (read_le32(header) != RAW_MAGIC) {
    progress->issue = RFID_RAW_ISSUE_SIGNATURE;
    return ESP_ERR_INVALID_RESPONSE;
  }
  if (read_le32(header + RAW_VERSION_OFFSET) != RAW_VERSION) {
    progress->offset = RAW_VERSION_OFFSET;
    progress->issue = RFID_RAW_ISSUE_VERSION;
    return ESP_ERR_NOT_SUPPORTED;
  }
  uint32_t limit = read_le32(header + RAW_LIMIT_OFFSET);
  uint32_t hz_bits = read_le32(header + RAW_FREQUENCY_OFFSET);
  uint32_t duty_bits = read_le32(header + RAW_DUTY_OFFSET);
  float hz, duty;
  memcpy(&hz, &hz_bits, sizeof(hz));
  memcpy(&duty, &duty_bits, sizeof(duty));
  if (!(hz >= RAW_MIN_HZ && hz <= RAW_MAX_HZ)) {
    progress->offset = RAW_FREQUENCY_OFFSET;
    progress->issue = RFID_RAW_ISSUE_CARRIER;
    return ESP_ERR_INVALID_RESPONSE;
  }
  if (!(duty > 0 && duty < 1)) {
    progress->offset = RAW_DUTY_OFFSET;
    progress->issue = RFID_RAW_ISSUE_DUTY;
    return ESP_ERR_INVALID_RESPONSE;
  }
  if (!limit || limit > RAW_BLOCK_MAX) {
    progress->offset = RAW_LIMIT_OFFSET;
    progress->issue = RFID_RAW_ISSUE_BLOCK_LIMIT;
    return ESP_ERR_INVALID_RESPONSE;
  }
  progress->offset = RFID_FILE_RAW_HEADER_SIZE;
  out_totals->hz = (uint32_t)(hz + RAW_ROUND);
  out_totals->duty = (uint32_t)(duty * RAW_SCALE + RAW_ROUND);
  *out_limit = limit;
  return ESP_OK;
}

static esp_err_t
read_totals(FILE *file, rfid_file_raw_scan_t *scan, rfid_file_raw_totals_t *out_totals) {
  uint32_t limit;
  rfid_file_raw_progress_t *progress = &scan->progress;
  esp_err_t error = read_header(file, progress, out_totals, &limit);
  if (error != ESP_OK)
    return error;
  if (progress->offset == progress->size) {
    progress->issue = RFID_RAW_ISSUE_MISSING_BODY;
    return ESP_ERR_INVALID_RESPONSE;
  }
  uint8_t *buffer = heap_caps_malloc(RAW_CHUNK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "RAW statistics allocation failed");
    return ESP_ERR_NO_MEM;
  }
  error = ESP_ERR_INVALID_RESPONSE;
  uint32_t chunks = 0;
  while (progress->offset < progress->size) {
    if (progress->size - progress->offset < sizeof(uint32_t)) {
      progress->offset = progress->size;
      progress->issue = RFID_RAW_ISSUE_SHORT_LENGTH;
      goto cleanup;
    }
    if (fread(buffer, 1, sizeof(uint32_t), file) != sizeof(uint32_t) || ferror(file)) {
      error = ESP_FAIL;
      goto cleanup;
    }
    uint32_t remaining = read_le32(buffer);
    if (!remaining || remaining > limit) {
      progress->issue = RFID_RAW_ISSUE_BLOCK_LENGTH;
      goto cleanup;
    }
    progress->offset += sizeof(uint32_t);
    if (remaining > progress->size - progress->offset) {
      progress->offset = progress->size;
      progress->issue = RFID_RAW_ISSUE_SHORT_BLOCK;
      goto cleanup;
    }
    uint32_t value = 0, high = 0;
    unsigned shift = 0;
    bool has_high = false;
    while (remaining) {
      if (scan->is_cancelled && scan->is_cancelled(chunks, progress)) {
        error = ESP_ERR_NOT_FINISHED;
        goto cleanup;
      }
      size_t count = remaining > RAW_CHUNK_SIZE ? RAW_CHUNK_SIZE : remaining;
      if (fread(buffer, 1, count, file) != count || ferror(file)) {
        error = ESP_FAIL;
        goto cleanup;
      }
      chunks++;
      remaining -= count;
      for (size_t i = 0; i < count; i++) {
        uint8_t byte = buffer[i];
        if (shift == RAW_FINAL_SHIFT && byte > RAW_FINAL_MAX) {
          progress->offset += (uint32_t)i;
          progress->issue = RFID_RAW_ISSUE_OVERFLOW;
          goto cleanup;
        }
        value |= (uint32_t)(byte & RAW_DIGIT) << shift;
        if (byte & RAW_MORE) {
          shift += RAW_DIGIT_BITS;
          continue;
        }
        if (shift && !byte) {
          progress->offset += (uint32_t)i;
          progress->issue = RFID_RAW_ISSUE_ENCODING;
          goto cleanup;
        }
        if (!has_high) {
          high = value;
        } else {
          out_totals->pairs++;
          if (!high || high > value) {
            out_totals->warnings++;
          } else {
            out_totals->high += high;
            out_totals->duration += value;
          }
        }
        has_high = !has_high;
        shift = 0;
        value = 0;
      }
      progress->offset += (uint32_t)count;
    }
    // A storage block must end on a pair boundary, even when the read buffer did not.
    if (shift || has_high) {
      progress->issue = shift ? RFID_RAW_ISSUE_SHORT_COUNTER : RFID_RAW_ISSUE_SHORT_PAIR;
      goto cleanup;
    }
    out_totals->blocks++;
  }
  if (fread(buffer, 1, 1, file) || ferror(file))
    error = ESP_FAIL;
  else if (scan->is_cancelled && scan->is_cancelled(chunks, progress))
    error = ESP_ERR_NOT_FINISHED;
  else
    error = ESP_OK;
cleanup:
  free(buffer);
  return error;
}

static esp_err_t read_record(const char *path,
                             rfid_protocol_record_t *out_record,
                             rfid_file_inspection_t *inspection) {
  size_t size = 0;
  esp_err_t error = check_regular(path, &size);
  if (error != ESP_OK)
    return error;
  FILE *file = NULL;
  char *text = heap_caps_malloc(size + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (text == NULL) {
    ESP_LOGE(TAG, "File read allocation failed");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  file = fopen(path, "rb");
  if (file == NULL) {
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    goto cleanup;
  }
  size_t count = fread(text, 1, size + 1U, file);
  if (ferror(file) || count != size) {
    error = ESP_FAIL;
  } else {
    error = parse_record(text, count, out_record, inspection);
    if (error == ESP_ERR_INVALID_ARG)
      error = ESP_ERR_INVALID_RESPONSE;
  }
cleanup:
  if (file && fclose(file) != 0)
    error = ESP_FAIL;
  free(text);
  if (error != ESP_OK)
    memset(out_record, 0, sizeof(*out_record));
  return error;
}

static esp_err_t open_record(const char *path,
                             rfid_protocol_record_t *out_record,
                             const rfid_protocol_record_t *replacement,
                             rfid_file_problem_t *out_problem) {
  rfid_file_inspection_t inspection = {.is_loading = true};
  esp_err_t error = read_record(path, out_record, &inspection);
  if (error == ESP_OK && replacement && replacement->protocol != out_record->protocol) {
    *out_record = (rfid_protocol_record_t){0};
    if (out_problem) {
      out_problem->code = RFID_FILE_PROBLEM_EDIT_PROTOCOL;
      out_problem->line = inspection.protocol_line;
    }
    return ESP_ERR_INVALID_ARG;
  }
  if (out_problem && (error == ESP_ERR_NOT_SUPPORTED || error == ESP_ERR_INVALID_RESPONSE)) {
    out_problem->code = inspection.problem;
    out_problem->line = inspection.position;
  }
  return error;
}

static esp_err_t store_record(const char *folder,
                              const char *name,
                              const rfid_protocol_record_t *record,
                              rfid_file_store_t options) {
  bool is_edit = options.is_edit;
  char path[PATH_SIZE];
  if (rfid_protocol_validate(record) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = make_path(folder, name, false, path);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(path, false);
  if (error != ESP_OK)
    return error;
  if (is_edit) {
    rfid_protocol_record_t existing;
    error = open_record(path, &existing, record, options.out_problem);
    if (error != ESP_OK) {
      vfs_sdcard_release();
      return feedback(error, "Open for edit");
    }
  }
  char *text = heap_caps_malloc(RFID_FILE_TEXT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (text == NULL) {
    ESP_LOGE(TAG, "File save allocation failed");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  int length = snprintf(text,
                        RFID_FILE_TEXT_MAX,
                        "Filetype: Flipper RFID key\nVersion: 1\nKey type: %s\nData:",
                        rfid_protocol_info(record->protocol)->name);
  if (length < 0 || (size_t)length >= RFID_FILE_TEXT_MAX - record->length * FILE_BYTE_COLUMNS -
                                          HEX_DIGITS_PER_BYTE) {
    error = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }
  for (uint8_t i = 0; i < record->length; i++) {
    length += snprintf(text + length, RFID_FILE_TEXT_MAX - length, " %02X", record->data[i]);
  }
  text[length++] = '\n';
  error = create_library();
  if (error != ESP_OK)
    goto cleanup;
  if (is_edit) {
    error = replace_checked(path, text, length, false);
  } else {
    error = write_new(path, text, length);
    if (error == ESP_ERR_INVALID_STATE)
      error = RFID_FILE_ERR_NAME_IN_USE;
  }
cleanup:
  free(text);
  vfs_sdcard_release();
  return feedback(error, is_edit ? "Edit" : "Save");
}

static esp_err_t write_new(const char *path, const char *text, size_t length) {
  int descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, FILE_MODE);
  if (descriptor < 0) {
    return errno == EEXIST ? ESP_ERR_INVALID_STATE : ESP_FAIL;
  }
  esp_err_t error = ESP_OK;
  if (write(descriptor, text, length) != (ssize_t)length || fsync(descriptor) != 0)
    error = ESP_FAIL;
  if (close(descriptor) != 0)
    error = ESP_FAIL;
  if (error != ESP_OK && unlink(path) != 0) {
    ESP_LOGE(TAG, "Failed to remove incomplete record");
  }
  return error;
}

static esp_err_t check_regular(const char *path, size_t *out_size) {
  struct stat info;
  if (inspect_entry(path, &info) != 0)
    return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  if (!S_ISREG(info.st_mode))
    return ESP_ERR_INVALID_ARG;
  if (out_size != NULL) {
    if (info.st_size <= 0 || (uintmax_t)info.st_size > RFID_FILE_TEXT_MAX) {
      return ESP_ERR_INVALID_SIZE;
    }
    *out_size = (size_t)info.st_size;
  }
  return ESP_OK;
}

static esp_err_t
resolve_favorite(char *path, const char *name, rfid_file_cancel_cb_t is_cancelled, char *out_name) {
  // A FAT lookup accepts case aliases. Locate needs the spelling returned by the directory.
  char *separator = strrchr(path, '/');
  if (!separator)
    return ESP_ERR_INVALID_ARG;
  *separator = 0;
  DIR *directory = opendir(path);
  if (!directory)
    return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  esp_err_t error = ESP_ERR_NOT_FOUND;
  for (uint32_t scanned = 0;; scanned++) {
    if (is_cancelled && is_cancelled(scanned)) {
      error = ESP_ERR_NOT_FINISHED;
      break;
    }
    errno = 0;
    struct dirent *entry = readdir(directory);
    if (!entry) {
      if (errno)
        error = ESP_FAIL;
      break;
    }
    if (scanned == RFID_FILE_SCAN_MAX) {
      error = ESP_ERR_INVALID_SIZE;
      break;
    }
    if (!decode_entry(entry->d_name, out_name) || !rfid_text_names_equal(name, out_name))
      continue;
    bool is_folder;
    error = entry_type(path, entry, &is_folder);
    if (error == ESP_OK && is_folder)
      error = ESP_ERR_INVALID_ARG;
    break;
  }
  if (closedir(directory))
    error = ESP_FAIL;
  return error;
}

static esp_err_t
read_favorites(bool create, rfid_favorites_catalog_t **out_catalog, bool *out_exists) {
  struct stat info;
  *out_catalog = NULL;
  *out_exists = inspect_entry(FAVORITE_INDEX, &info) == 0;
  if (*out_exists) {
    if (!S_ISREG(info.st_mode) || info.st_size <= 0 ||
        (uintmax_t)info.st_size >= RFID_FAVORITES_BUFFER_SIZE)
      return ESP_ERR_INVALID_RESPONSE;
  } else {
    if (errno != ENOENT)
      return ESP_FAIL;
    if (check_absent(FAVORITE_INDEX BACKUP_SUFFIX) != ESP_OK ||
        check_absent(FAVORITE_INDEX TEMP_SUFFIX) != ESP_OK)
      return ESP_ERR_INVALID_RESPONSE;
    if (!create)
      return ESP_OK;
  }
  esp_err_t error = ESP_OK;
  rfid_favorites_catalog_t *catalog =
      heap_caps_malloc(sizeof(*catalog), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!catalog) {
    ESP_LOGE(TAG, "Cannot allocate favorites");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  memset(catalog, 0, sizeof(*catalog));
  if (*out_exists) {
    FILE *file = fopen(FAVORITE_INDEX, "rb");
    if (!file) {
      error = ESP_FAIL;
      goto cleanup;
    }
    size_t size = (size_t)info.st_size;
    if (fread(catalog->text, 1, size + 1U, file) != size || ferror(file))
      error = ESP_FAIL;
    if (fclose(file))
      error = ESP_FAIL;
    if (error != ESP_OK)
      goto cleanup;
    error = rfid_favorites_decode(catalog, size);
    if (error != ESP_OK)
      goto cleanup;
  }
  *out_catalog = catalog;
  return ESP_OK;

cleanup:
  free(catalog);
  return error;
}

static esp_err_t write_favorites(rfid_favorites_catalog_t *catalog, bool exists, bool keep_backup) {
  size_t size;
  esp_err_t error = rfid_favorites_encode(catalog, &size);
  if (error != ESP_OK)
    return error;
  if (exists) {
    error = replace_checked(FAVORITE_INDEX, catalog->text, size, keep_backup);
  } else {
    error = write_new(FAVORITE_INDEX TEMP_SUFFIX, catalog->text, size);
    if (error == ESP_OK && rename(FAVORITE_INDEX TEMP_SUFFIX, FAVORITE_INDEX)) {
      error = ESP_FAIL;
      if (unlink(FAVORITE_INDEX TEMP_SUFFIX))
        ESP_LOGE(TAG, "Incomplete favorites index retained");
    }
  }
  return error == ESP_ERR_INVALID_STATE ? ESP_ERR_INVALID_RESPONSE : error;
}

static void finish_favorites(bool commit) {
  if (commit) {
    if (unlink(FAVORITE_INDEX BACKUP_SUFFIX)) {
      ESP_LOGW(TAG, "Previous favorites index retained");
      led_signal_warning();
    }
    return;
  }
  if (rename(FAVORITE_INDEX, FAVORITE_INDEX TEMP_SUFFIX) ||
      rename(FAVORITE_INDEX BACKUP_SUFFIX, FAVORITE_INDEX) || unlink(FAVORITE_INDEX TEMP_SUFFIX)) {
    ESP_LOGE(TAG, "Check favorites index and recovery files");
    led_signal_error();
  }
}

static esp_err_t change_in_folder(const char *folder, const char *name, const char *destination) {
  char source[PATH_SIZE], target[PATH_SIZE];
  esp_err_t error = entry_path(folder, name, source);
  if (error == ESP_OK && destination)
    error = entry_path(folder, destination, target);
  if (error != ESP_OK)
    return error;
  error = begin_folder_io(source, false);
  if (error != ESP_OK)
    return error;
  error = change_file(
      source, destination ? target : NULL, folder, name, destination ? folder : NULL, destination);
  vfs_sdcard_release();
  return feedback(error, destination ? "Rename" : "Delete");
}

static esp_err_t change_file(const char *source,
                             const char *target,
                             const char *folder,
                             const char *name,
                             const char *new_folder,
                             const char *new_name) {
  // FatFS unlink can also remove empty directories.
  esp_err_t error = check_regular(source, NULL);
  if (error != ESP_OK)
    return error;
  if (target) {
    error = check_absent(target);
    if (error == ESP_ERR_INVALID_STATE)
      return RFID_FILE_ERR_NAME_IN_USE;
    if (error != ESP_OK)
      return error;
  }
  bool exists = false, changed = false;
  rfid_favorites_catalog_t *catalog = NULL;
  error = read_favorites(false, &catalog, &exists);
  if (error != ESP_OK)
    return error;
  if (catalog) {
    error = rfid_favorites_retarget(catalog, folder, name, new_folder, new_name, &changed);
    // Keep the old index until the file change succeeds. A failed deletion is reversible here.
    if (error == ESP_OK && changed)
      error = write_favorites(catalog, exists, true);
    free(catalog);
    if (error != ESP_OK)
      return error;
  }
  if (target) {
    if (rename(source, target))
      error = errno == EEXIST ? RFID_FILE_ERR_NAME_IN_USE : ESP_FAIL;
  } else if (unlink(source)) {
    error = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  }
  if (changed)
    finish_favorites(error == ESP_OK);
  return error;
}

static esp_err_t check_absent(const char *path) {
  struct stat info;
  if (inspect_entry(path, &info) == 0)
    return ESP_ERR_INVALID_STATE;
  return errno == ENOENT ? ESP_OK : ESP_FAIL;
}

static esp_err_t
replace_checked(const char *path, const char *text, size_t length, bool keep_backup) {
  char backup[PATH_SIZE + sizeof(BACKUP_SUFFIX)];
  char temporary[PATH_SIZE + sizeof(TEMP_SUFFIX)];
  snprintf(backup, sizeof(backup), "%s" BACKUP_SUFFIX, path);
  snprintf(temporary, sizeof(temporary), "%s" TEMP_SUFFIX, path);
  esp_err_t error = check_absent(backup);
  if (error == ESP_OK)
    error = write_new(temporary, text, length);
  if (error != ESP_OK)
    return error;
  // FAT cannot replace a destination. Keep the original until the synced copy is in place.
  if (rename(path, backup) != 0) {
    error = ESP_FAIL;
  } else if (rename(temporary, path) != 0) {
    error = ESP_FAIL;
    if (rename(backup, path) != 0)
      ESP_LOGE(TAG, "Restore failed, original retained in .bak");
  } else if (!keep_backup && unlink(backup) != 0) {
    ESP_LOGW(TAG, "Record committed, previous copy retained in .bak");
    led_signal_warning();
  }
  if (error != ESP_OK && unlink(temporary) != 0)
    ESP_LOGE(TAG, "Temporary file retained");
  return error;
}

static int inspect_entry(const char *path, struct stat *out_info) {
#if defined(ESP_PLATFORM)
  // The microSD VFS uses FatFS, which has no symbolic links.
  return stat(path, out_info);
#else
  return lstat(path, out_info);
#endif
}

static bool valid_name(const char *name) {
  return rfid_file_name_is_valid(name, false);
}

static bool decode_entry(const char *source, char *out_name) {
  return decode_vfs(source, out_name, RFID_FILE_NAME_SIZE);
}

static bool decode_vfs(const char *source, char *out_name, size_t capacity) {
  size_t length = strnlen(source, capacity);
  if (length >= capacity)
    return false;
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
  size_t used = 0;
  for (size_t i = 0; i < length; i++) {
    uint8_t byte = (uint8_t)source[i];
    uint32_t point = ff_oem2uni(byte, FF_CODE_PAGE);
    if (!point || ff_uni2oem(point, FF_CODE_PAGE) != byte)
      return false;
    size_t width = point <= ASCII_DELETE ? 1U : point < UTF8_THREE_MIN ? 2U : 3U;
    if (used + width >= capacity)
      return false;
    if (width == 1U) {
      out_name[used++] = (char)point;
      continue;
    }
    if (width == 3U) {
      out_name[used++] = (char)(UTF8_MIN_THREE | (point >> (UTF8_PAYLOAD_BITS * 2U)));
      out_name[used++] =
          (char)(UTF8_FIRST_CONTINUATION | ((point >> UTF8_PAYLOAD_BITS) & UTF8_PAYLOAD_MASK));
    } else {
      out_name[used++] = (char)(UTF8_TWO_PREFIX | (point >> UTF8_PAYLOAD_BITS));
    }
    out_name[used++] = (char)(UTF8_FIRST_CONTINUATION | (point & UTF8_PAYLOAD_MASK));
  }
  out_name[used] = '\0';
#else
  memcpy(out_name, source, length + 1U);
#endif
  return true;
}

static esp_err_t
build_path(const char *root, const char *folder, const char *name, char *out_path) {
  if (!folder || strnlen(folder, RFID_FILE_NAME_SIZE) == RFID_FILE_NAME_SIZE) {
    return ESP_ERR_INVALID_ARG;
  }
  strcpy(out_path, root);
  size_t length = strlen(root);
  if (*folder) {
    const char *part = folder;
    for (;;) {
      const char *end = strchr(part, '/');
      size_t size = end ? (size_t)(end - part) : strlen(part);
      if (!rfid_text_component_is_valid(part, size))
        return ESP_ERR_INVALID_ARG;
      if (!end)
        break;
      part = end + 1;
    }
    out_path[length++] = '/';
    esp_err_t error = encode_name(folder, out_path + length);
    if (error != ESP_OK)
      return error;
    length += strlen(out_path + length);
  }
  if (!name)
    return ESP_OK;
  out_path[length] = '/';
  return encode_name(name, out_path + length + 1U);
}

static esp_err_t folder_path(const char *folder, char *out_path) {
  return build_path(RFID_FILE_DIRECTORY, folder, NULL, out_path);
}

static esp_err_t make_path(const char *folder, const char *name, bool is_report, char *out_path) {
  if (!rfid_file_name_is_valid(name, is_report))
    return ESP_ERR_INVALID_ARG;
  return entry_path(folder, name, out_path);
}

static esp_err_t entry_path(const char *folder, const char *name, char *out_path) {
  return build_path(RFID_FILE_DIRECTORY, folder, name, out_path);
}

static esp_err_t encode_name(const char *name, char *basename) {
#if defined(CONFIG_FATFS_API_ENCODING_ANSI_OEM)
  // The VFS consumes the configured OEM code page. Never substitute a different filename.
  const uint8_t *bytes = (const uint8_t *)name;
  while (*bytes) {
    uint32_t point = *bytes++;
    if (point > ASCII_DELETE) {
      if (point >= UTF8_MIN_FOUR)
        return ESP_ERR_NOT_SUPPORTED;
      unsigned remaining = point < UTF8_MIN_THREE ? 1U : 2U;
      point &= UTF8_PAYLOAD_MASK >> remaining;
      while (remaining) {
        point = (point << UTF8_PAYLOAD_BITS) | (*bytes++ & UTF8_PAYLOAD_MASK);
        remaining--;
      }
    }
    uint16_t byte = ff_uni2oem(point, FF_CODE_PAGE);
    if (!byte || byte > UINT8_MAX || ff_oem2uni(byte, FF_CODE_PAGE) != point) {
      return ESP_ERR_NOT_SUPPORTED;
    }
    *basename++ = (char)byte;
  }
  *basename = '\0';
#else
  if (basename != name)
    strcpy(basename, name);
#endif
  return ESP_OK;
}

static int hex_digit(char value) {
  if (value >= '0' && value <= '9')
    return value - '0';
  if (value >= 'a' && value <= 'f')
    return value - 'a' + 10;
  if (value >= 'A' && value <= 'F')
    return value - 'A' + 10;
  return -1;
}
static esp_err_t begin_io(void) {
  if (!vfs_sdcard_try_acquire())
    return ESP_ERR_INVALID_STATE;
  if (vfs_sdcard_is_mounted())
    return ESP_OK;
  vfs_sdcard_release();
  return ESP_ERR_INVALID_STATE;
}

static esp_err_t directory_status(const char *directory) {
  struct stat root;
  if (inspect_entry(directory, &root) != 0) {
    return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
  }
  return S_ISDIR(root.st_mode) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static esp_err_t create_library(void) {
  esp_err_t error = storage_mkdir_recursive(RFID_FILE_DIRECTORY);
  // A concurrent creator can make mkdir return EEXIST for a non-directory.
  return error == ESP_OK ? directory_status(RFID_FILE_DIRECTORY) : error;
}

static esp_err_t
begin_report_io(const char *folder, const char *name, bool is_archive, char *out_path) {
  if (is_archive && !rfid_text_folder_is_writable(folder))
    return ESP_ERR_INVALID_ARG;
  const char *root = is_archive ? RFID_FILE_ARCHIVE_DIRECTORY : RFID_FILE_DIRECTORY;
  esp_err_t error = build_path(root, folder, name, out_path);
  return error == ESP_OK ? begin_path_io(root, out_path, false) : error;
}

static esp_err_t begin_folder_io(char *path, bool is_directory) {
  return begin_path_io(RFID_FILE_DIRECTORY, path, is_directory);
}

static esp_err_t begin_path_io(const char *root, char *path, bool is_directory) {
  esp_err_t error = begin_io();
  if (error != ESP_OK)
    return error;
  error = check_ancestors(root, path, is_directory);
  if (error != ESP_OK)
    vfs_sdcard_release();
  return error;
}

static esp_err_t check_ancestors(const char *root, char *path, bool is_directory) {
  char *part = path + strlen(root);
  esp_err_t error = directory_status(root);
  // A missing library is valid for the first save or an empty directory listing.
  if (error == ESP_ERR_NOT_FOUND && !strcmp(root, RFID_FILE_DIRECTORY) &&
      (!*part || (!is_directory && !strchr(part + 1, '/')))) {
    error = ESP_OK;
  }
  if (error != ESP_OK)
    return error;
  while (*part) {
    char *end = strchr(part + 1, '/');
    if (!end && !is_directory)
      break;
    if (end)
      *end = 0;
    struct stat info;
    int result = inspect_entry(path, &info);
    if (end)
      *end = '/';
    if (result || !S_ISDIR(info.st_mode)) {
      return result && errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_ERR_INVALID_STATE;
    }
    if (!end)
      break;
    part = end;
  }
  return ESP_OK;
}

static esp_err_t feedback(esp_err_t error, const char *action) {
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "%s completed", action);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "%s failed: %s", action, esp_err_to_name(error));
    led_signal_error();
  }
  return error;
}
