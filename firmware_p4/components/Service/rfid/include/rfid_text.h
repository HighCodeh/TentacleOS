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

#ifndef RFID_TEXT_H
#define RFID_TEXT_H

#include "rfid_file.h"

#ifdef __cplusplus
extern "C" {
#endif

bool rfid_text_name_is_valid(const char *name, bool is_report);
const char *rfid_text_raw_issue(rfid_file_raw_issue_t issue);
bool rfid_text_raw_name_is_valid(const char *name);
rfid_file_raw_part_t rfid_text_raw_part(const char *name);
/* A paired report never accepts a caller-supplied second path. */
esp_err_t rfid_text_raw_part_name(const char *name,
                                  rfid_file_raw_part_t part,
                                  char out_name[RFID_FILE_NAME_SIZE]);
bool rfid_text_file_is_valid(const char *name);
bool rfid_text_folder_is_visible(const char *folder);
bool rfid_text_folder_is_writable(const char *folder);
bool rfid_text_names_equal(const char *left, const char *right);
bool rfid_text_move_is_valid(const char *folder, const char *name, const char *destination);
bool rfid_text_raw_rename_is_valid(const char *folder, const char *name, const char *destination);
bool rfid_text_favorite_query_is_valid(const rfid_file_favorite_query_t *query,
                                       const char *folder,
                                       const char *name);
bool rfid_text_favorites_are_valid(const rfid_file_favorites_t *result,
                                   const rfid_file_favorite_query_t *query,
                                   const char *folder,
                                   const char *name);
bool rfid_text_path_matches(const rfid_file_path_t *path, const char *folder, const char *name);
bool rfid_text_matches(const char *name, const char *query);
bool rfid_text_search_is_valid(const char *query, const char *after_folder, const char *after_name);
bool rfid_text_results_are_valid(const rfid_file_paths_t *paths,
                                 const char *query,
                                 const char *after_folder,
                                 const char *after_name,
                                 bool is_archive);
bool rfid_text_component_is_valid(const char *text, size_t length);
bool rfid_text_path_is_valid(const char *text);
bool rfid_text_report_is_valid(const char *text);
/* Prefix length includes the separator when listing a non-root folder. */
bool rfid_text_entry_is_visible(const char *name,
                                bool is_folder,
                                bool include_folders,
                                size_t prefix_size);
/* A null folder selects the original files-only listing. */
bool rfid_text_page_is_valid(const rfid_file_page_t *page, const char *folder, const char *after);
bool rfid_text_raw_page_is_valid(const rfid_file_page_t *page,
                                 const char *folder,
                                 const char *after);
bool rfid_text_location_is_valid(const rfid_file_page_t *page,
                                 const char *folder,
                                 const char *name);
bool rfid_text_raw_location_is_valid(const rfid_file_page_t *page,
                                     const char *folder,
                                     const char *name);

#ifdef __cplusplus
}
#endif

#endif
