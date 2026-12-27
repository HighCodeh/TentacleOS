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

#ifndef RFID_FILE_H
#define RFID_FILE_H

#include "rfid_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_FILE_VOLUME             "/sdcard"
#define RFID_FILE_DIRECTORY          RFID_FILE_VOLUME "/rfid"
#define RFID_FILE_ARCHIVE_DIRECTORY  RFID_FILE_VOLUME "/lfrfid"
#define RFID_FILE_EXTENSION          ".rfid"
#define RFID_FILE_RAW_EXTENSION      ".raw"
#define RFID_FILE_RAW_MAX            (4U * 1024U * 1024U)
#define RFID_FILE_RAW_HEADER_SIZE    20U
#define RFID_FILE_RAW_MIN_BLOCK_SIZE (sizeof(uint32_t) + 2U)
#define RFID_FILE_NAME_SIZE          64U
#define RFID_FILE_TEXT_MAX           512U
#define RFID_FILE_PAGE_SIZE          8U
#define RFID_FILE_PATH_PAGE_SIZE     4U
#define RFID_FILE_FAVORITE_MAX       32U
#define RFID_FILE_FAVORITE_PAGES     (RFID_FILE_FAVORITE_MAX / RFID_FILE_PATH_PAGE_SIZE)
#define RFID_FILE_SCAN_MAX           4096U

/* A destination already exists and must not be replaced. */
#define RFID_FILE_ERR_NAME_IN_USE ESP_ERR_NOT_ALLOWED
/* A signal job can also get ESP_ERR_NOT_ALLOWED from the LF idle check. */
#define RFID_FILE_ERR_REPORT_IN_USE ((esp_err_t)0x524601)

typedef bool (*rfid_file_cancel_cb_t)(uint32_t scanned);

typedef enum {
  RFID_FILE_PROBLEM_NONE,
  RFID_FILE_PROBLEM_LEGACY,
  RFID_FILE_PROBLEM_VERSION,
  RFID_FILE_PROBLEM_PROTOCOL,
  RFID_FILE_PROBLEM_SYNTAX,
  RFID_FILE_PROBLEM_LENGTH,
  RFID_FILE_PROBLEM_LEGACY_LENGTH,
  RFID_FILE_PROBLEM_NUL,
  RFID_FILE_PROBLEM_EDIT_PROTOCOL,
  RFID_FILE_PROBLEM_COUNT
} rfid_file_problem_code_t;

typedef struct {
  rfid_file_problem_code_t code;
  uint16_t line;
} rfid_file_problem_t;

typedef enum {
  RFID_RAW_ISSUE_NONE,
  RFID_RAW_ISSUE_SHORT_HEADER,
  RFID_RAW_ISSUE_SIGNATURE,
  RFID_RAW_ISSUE_VERSION,
  RFID_RAW_ISSUE_CARRIER,
  RFID_RAW_ISSUE_DUTY,
  RFID_RAW_ISSUE_BLOCK_LIMIT,
  RFID_RAW_ISSUE_MISSING_BODY,
  RFID_RAW_ISSUE_SHORT_LENGTH,
  RFID_RAW_ISSUE_BLOCK_LENGTH,
  RFID_RAW_ISSUE_SHORT_BLOCK,
  RFID_RAW_ISSUE_OVERFLOW,
  RFID_RAW_ISSUE_ENCODING,
  RFID_RAW_ISSUE_SHORT_COUNTER,
  RFID_RAW_ISSUE_SHORT_PAIR,
  RFID_RAW_ISSUE_COUNT
} rfid_file_raw_issue_t;

typedef enum {
  RFID_RAW_PART_NONE,
  RFID_RAW_PART_ASK,
  RFID_RAW_PART_PSK,
  RFID_RAW_PART_COUNT
} rfid_file_raw_part_t;

typedef struct {
  uint32_t size;
  // Next byte to check, or the offending field/first missing byte on failure.
  uint32_t offset;
  rfid_file_raw_issue_t issue;
  rfid_file_raw_part_t part;
} rfid_file_raw_progress_t;

typedef bool (*rfid_file_raw_cancel_cb_t)(uint32_t chunks,
                                          const rfid_file_raw_progress_t *progress);

typedef struct {
  rfid_file_raw_cancel_cb_t is_cancelled;
  rfid_file_raw_progress_t progress;
  // For a pair, size and offset always belong to the indicated file.
  bool is_pair;
} rfid_file_raw_scan_t;

/* RAW pulses are bounded by the RMT capture buffer and never expose a file handle. */
esp_err_t rfid_file_raw_save_in(const char *folder,
                                const char *name,
                                bool is_archive,
                                const lf_rfid_rmt_pulse_t *pulses,
                                size_t count);
esp_err_t rfid_file_raw_load_in(const char *folder,
                                const char *name,
                                bool is_archive,
                                lf_rfid_rmt_pulse_t *pulses,
                                size_t capacity,
                                size_t *out_count);

typedef struct {
  char names[RFID_FILE_PAGE_SIZE][RFID_FILE_NAME_SIZE];
  uint8_t count;
  bool has_more;
  bool is_folder[RFID_FILE_PAGE_SIZE];
  // Locate only. The zero-based position counts every visible entry in this folder.
  uint16_t position;
  char cursor[RFID_FILE_NAME_SIZE];
} rfid_file_page_t;

typedef struct {
  char folder[RFID_FILE_NAME_SIZE];
  char name[RFID_FILE_NAME_SIZE];
} rfid_file_path_t;

typedef struct {
  rfid_file_path_t entries[RFID_FILE_PATH_PAGE_SIZE];
  uint8_t count;
  bool has_more;
} rfid_file_paths_t;

typedef enum {
  RFID_FAVORITE_LIST,
  RFID_FAVORITE_PIN,
  RFID_FAVORITE_UNPIN,
  RFID_FAVORITE_UP,
  RFID_FAVORITE_DOWN,
  RFID_FAVORITE_COUNT
} rfid_favorite_action_t;

typedef struct {
  rfid_favorite_action_t action;
  uint8_t page;
} rfid_file_favorite_query_t;

typedef struct {
  rfid_file_paths_t paths;
  rfid_favorite_action_t action;
  uint8_t position;
  uint8_t total;
} rfid_file_favorites_t;

/* Validate the UTF-8 interface syntax, then check representability on the selected VFS. */
bool rfid_file_name_is_valid(const char *name, bool is_report);
esp_err_t rfid_file_check_name(const char *name, bool is_report);
/* A borrowed relative path, empty at either root. NULL for paths outside the RFID trees. */
const char *rfid_file_relative_path(const char *path, bool *out_archive);
/* Convert the UTF-8 path in place after the caller has checked the Files sandbox. */
esp_err_t rfid_file_path_to_vfs(char *path, size_t capacity);
/* For Files labels and listing responses. The source and destination must be distinct. */
esp_err_t rfid_file_from_vfs(const char *entry, char *out_text, size_t capacity);
/* Decode a complete VFS record or RAW basename for Files. Record operations still require .rfid. */
esp_err_t rfid_file_entry_name(const char *entry, char *out_name, size_t capacity);
/* Idempotent, fixed root only. Call from a worker with the normal storage policy. */
esp_err_t rfid_file_prepare_library(void);
/* Empty means the library root. Only existing relative subfolders are accepted. */
esp_err_t rfid_file_check_folder(const char *folder, const char *cursor);
esp_err_t rfid_file_entry_folder(const char *entry, char *out_folder, size_t capacity);
esp_err_t
rfid_file_load_in(const char *folder, const char *name, rfid_protocol_record_t *out_record);
/* Report a format problem from the actual open, without exposing the rejected record. */
esp_err_t rfid_file_load_checked(const char *folder,
                                 const char *name,
                                 rfid_protocol_record_t *out_record,
                                 rfid_file_problem_t *out_problem);
esp_err_t rfid_file_edit_checked(const char *folder,
                                 const char *name,
                                 const rfid_protocol_record_t *record,
                                 rfid_file_problem_t *out_problem);
esp_err_t
rfid_file_save_in(const char *folder, const char *name, const rfid_protocol_record_t *record);
esp_err_t
rfid_file_edit_in(const char *folder, const char *name, const rfid_protocol_record_t *record);
esp_err_t rfid_file_rename_in(const char *folder, const char *name, const char *destination);
esp_err_t rfid_file_create_folder(const char *folder);
esp_err_t rfid_file_move(const char *folder, const char *name, const char *destination);
/* RAW changes are explicit and never parse or rewrite the file. */
esp_err_t rfid_file_raw_rename(const char *folder, const char *name, const char *destination);
esp_err_t rfid_file_raw_delete(const char *folder, const char *name);
/* Pin resolves the on-card basename before committing the index. Removal selects a neighbor. */
esp_err_t rfid_file_favorites(const rfid_file_favorite_query_t *query,
                              const char *folder,
                              const char *name,
                              rfid_file_cancel_cb_t is_cancelled,
                              rfid_file_favorites_t *out_favorites);
esp_err_t rfid_file_delete_in(const char *folder, const char *name);
esp_err_t rfid_file_browse(const char *folder,
                           const char *after_name,
                           rfid_file_cancel_cb_t is_cancelled,
                           rfid_file_page_t *out_page);
esp_err_t rfid_file_browse_raw(const char *folder,
                               const char *after_name,
                               rfid_file_cancel_cb_t is_cancelled,
                               rfid_file_page_t *out_page);
/* Optional scan state is local to the caller. No partial statistics on failure or cancellation. */
esp_err_t rfid_file_analyze_raw(const char *folder,
                                const char *name,
                                bool is_archive,
                                rfid_file_raw_scan_t *scan,
                                char *out_report);
/* File metadata only. No record or RAW sample leaves the storage worker. */
esp_err_t
rfid_file_describe(const char *folder, const char *name, bool is_archive, char *out_report);
/* Search visible basenames in one tree. The exclusive cursor is a folder/name pair. */
esp_err_t rfid_file_search(const char *query,
                           const char *after_folder,
                           const char *after_name,
                           bool is_archive,
                           rfid_file_cancel_cb_t is_cancelled,
                           rfid_file_paths_t *out_paths);
/* Exact visible basename, including folders. Returns its page without opening a record. */
esp_err_t rfid_file_locate(const char *folder,
                           const char *name,
                           rfid_file_cancel_cb_t is_cancelled,
                           rfid_file_page_t *out_page);
esp_err_t rfid_file_locate_raw(const char *folder,
                               const char *name,
                               rfid_file_cancel_cb_t is_cancelled,
                               rfid_file_page_t *out_page);
/* Unknown format versions and protocol names return ESP_ERR_NOT_SUPPORTED, with no record. */
esp_err_t rfid_file_parse(const char *text, size_t size, rfid_protocol_record_t *out_record);
esp_err_t rfid_file_load(const char *name, rfid_protocol_record_t *out_record);
esp_err_t rfid_file_save(const char *name, const rfid_protocol_record_t *record);
esp_err_t rfid_file_edit(const char *name, const rfid_protocol_record_t *record);
esp_err_t rfid_file_rename(const char *name, const char *destination);
/* Read-only check for a new report. The subsequent save still requires exclusive creation. */
esp_err_t rfid_file_check_report_destination(const char *name);
esp_err_t rfid_file_save_report(const char *name, const char *text);
esp_err_t rfid_file_delete(const char *name);
esp_err_t rfid_file_list(const char *after_name, rfid_file_page_t *out_page);
/* Called between directory reads. Cancellation returns ESP_ERR_NOT_FINISHED and an empty page. */
esp_err_t rfid_file_list_controlled(const char *after_name,
                                    rfid_file_cancel_cb_t is_cancelled,
                                    rfid_file_page_t *out_page);

#ifdef __cplusplus
}
#endif
#endif
