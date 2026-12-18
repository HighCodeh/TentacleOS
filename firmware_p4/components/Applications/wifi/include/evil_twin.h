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

#ifndef EVIL_TWIN_H
#define EVIL_TWIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define EVIL_TWIN_TMPL_NAME_MAX 128U
#define EVIL_TWIN_MAX_TEMPLATES 19U
#define EVIL_TWIN_CATALOG_MAX   1024U

typedef bool (*evil_twin_catalog_cancel_cb_t)(void *context);

typedef struct {
  const char *dir_path;
  size_t capacity;
  evil_twin_catalog_cancel_cb_t is_cancelled;
  void *cancel_context;
} evil_twin_catalog_options_t;

/**
 * @brief PSRAM-backed sorted catalog of valid custom HTML templates.
 */
typedef struct {
  char (*names)[EVIL_TWIN_TMPL_NAME_MAX];
  size_t count;
  size_t capacity;
  size_t skipped_html_count;
  bool is_truncated;
} evil_twin_template_catalog_t;

/**
 * @brief Start an Evil Twin attack with the given SSID.
 *
 * @param ssid  SSID for the fake AP. Must not be NULL.
 */
void evil_twin_start_attack(const char *ssid);

/**
 * @brief Start an Evil Twin attack with a custom captive portal template.
 *
 * @param ssid           SSID for the fake AP. Must not be NULL.
 * @param template_path  Path to HTML template file, or NULL for default.
 */
void evil_twin_start_attack_with_template(const char *ssid, const char *template_path);

/**
 * @brief Stop the Evil Twin attack.
 */
void evil_twin_stop_attack(void);

/**
 * @brief Reset the captured password state.
 */
void evil_twin_reset_capture(void);

/**
 * @brief Check if a password has been captured.
 *
 * @return true if a password is available, false otherwise.
 */
bool evil_twin_has_password(void);

/**
 * @brief Get the last captured password.
 *
 * @param[out] out_buf  Buffer to store the password string.
 * @param len           Size of the output buffer.
 */
void evil_twin_get_last_password(char *out_buf, size_t len);

/**
 * @brief Check whether a filename is a valid custom HTML template name.
 *
 * Rejects hidden files (leading dot), path separators, control characters,
 * and extensions other than .html or .htm (case-insensitive).
 *
 * @param name  Basename to validate.
 * @return true if valid, false otherwise.
 */
bool evil_twin_is_template_name_valid(const char *name);

/**
 * @brief Validate that a byte buffer contains strict UTF-8 without NUL bytes.
 *
 * @param data  Buffer to check.
 * @param len   Number of bytes in data.
 * @return true if valid UTF-8 with no NUL bytes, false otherwise.
 */
bool evil_twin_is_valid_utf8(const uint8_t *data, size_t len);

/**
 * @brief Validate a template file on disk (regular file, size bounds, strict UTF-8, no NUL).
 *
 * @param path           Full path to the candidate file.
 * @param[out] out_size  Optional file size in bytes.
 * @return true if valid, false otherwise.
 */
bool evil_twin_is_template_file_valid(const char *path, size_t *out_size);

/**
 * @brief Load all valid custom HTML templates (up to EVIL_TWIN_CATALOG_MAX) sorted alphabetically.
 *
 * Allocates the name buffer in PSRAM. If more than EVIL_TWIN_CATALOG_MAX valid files
 * exist, retains the alphabetically first EVIL_TWIN_CATALOG_MAX entries and sets
 * out_catalog->is_truncated to true. Caller must release with evil_twin_catalog_free().
 *
 * @param dir_path          Directory to scan, or NULL for TOS_PATH_CAPTIVE_TMPL.
 * @param[out] out_catalog  Output catalog structure.
 * @return ESP_OK on success, ESP_ERR_NO_MEM on PSRAM failure, or directory error.
 */
esp_err_t evil_twin_catalog_load(const char *dir_path, evil_twin_template_catalog_t *out_catalog);

/**
 * @brief Load a sorted catalog with a caller-specified capacity (PSRAM-backed).
 *
 * @param dir_path          Directory to scan, or NULL for TOS_PATH_CAPTIVE_TMPL.
 * @param capacity          Maximum number of entries to retain (> 0).
 * @param[out] out_catalog  Output catalog structure.
 * @return ESP_OK on success, ESP_ERR_NO_MEM on PSRAM failure, or directory error.
 */
esp_err_t evil_twin_catalog_load_cap(const char *dir_path,
                                     size_t capacity,
                                     evil_twin_template_catalog_t *out_catalog);

/**
 * @brief Load a catalog with a cooperative cancellation callback.
 */
esp_err_t evil_twin_catalog_load_with_options(const evil_twin_catalog_options_t *options,
                                              evil_twin_template_catalog_t *out_catalog);

/**
 * @brief Free buffers held by a template catalog and reset its fields.
 *
 * @param catalog  Catalog to release (NULL-safe).
 */
void evil_twin_catalog_free(evil_twin_template_catalog_t *catalog);

/**
 * @brief List the alphabetically first valid custom HTML template filenames.
 *
 * Scans and sorts the directory before copying up to max_count entries.
 *
 * @param dir_path        Directory to scan, or NULL for TOS_PATH_CAPTIVE_TMPL.
 * @param[out] out_names  Output array of NUL-terminated basenames.
 * @param max_count       Capacity of out_names.
 * @param[out] out_count  Number of valid templates stored in out_names.
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG on bad arguments, or directory error.
 */
esp_err_t evil_twin_list_templates(const char *dir_path,
                                   char out_names[][EVIL_TWIN_TMPL_NAME_MAX],
                                   size_t max_count,
                                   size_t *out_count);

/**
 * @brief Find a matching thank-you HTML filename for the selected login template.
 *
 * Matches <stem>_thank_you.*, <stem>_thanks.*, or <stem>_obrigado.*
 * (also stripping a trailing _index suffix from <stem>).
 *
 * @param index_name  Selected login template basename.
 * @param names       Sorted array of available template basenames.
 * @param count       Number of entries in names.
 * @return Index into names[] if a paired file is found, or -1 otherwise.
 */
int evil_twin_find_paired_thanks(const char *index_name,
                                 const char names[][EVIL_TWIN_TMPL_NAME_MAX],
                                 size_t count);

/**
 * @brief Upload a custom login HTML template to the C5 over SPI.
 *
 * @param path  Path to the template file.
 * @return true on success, false on failure.
 */
bool evil_twin_upload_template(const char *path);

/**
 * @brief Upload a custom HTML template to a specific C5 slot over SPI.
 *
 * @param path  Path to the template file.
 * @param slot  SPI_WIFI_EVIL_TWIN_TMPL_INDEX (0) or SPI_WIFI_EVIL_TWIN_TMPL_THANKS (1).
 * @return true on success, false on failure.
 */
bool evil_twin_upload_template_slot(const char *path, uint8_t slot);

/**
 * @brief Clear uploaded custom template slot(s) on the C5 so flash defaults apply.
 *
 * @param slot  SPI_WIFI_EVIL_TWIN_TMPL_INDEX (0), _THANKS (1), or _ALL (2).
 * @return true on success, false on failure.
 */
bool evil_twin_clear_templates(uint8_t slot);

/**
 * @brief Save a captured password to the SD card as JSON.
 *
 * @param password  Password string to save. Must not be NULL or empty.
 * @return ESP_OK on verified save, error code otherwise.
 */
esp_err_t evil_twin_save_password(const char *password);

#ifdef __cplusplus
}
#endif

#endif // EVIL_TWIN_H
