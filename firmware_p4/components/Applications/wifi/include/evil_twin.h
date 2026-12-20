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

#define EVIL_TWIN_TMPL_NAME_MAX       128U
#define EVIL_TWIN_MAX_TEMPLATES       19U
#define EVIL_TWIN_CATALOG_MAX         1024U
#define EVIL_TWIN_SUBMISSION_JSON_MAX 2048U
#define EVIL_TWIN_HOTSPOT_CLIENT_MAX  8U

/** @brief One station currently connected to the captive-portal AP. */
typedef struct {
  uint8_t mac[6];
  int8_t rssi;
} evil_twin_hotspot_client_t;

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
  bool *has_thanks;
  size_t count;
  size_t capacity;
  size_t skipped_template_count;
  bool is_truncated;
} evil_twin_template_catalog_t;

/**
 * @brief Start an Evil Twin attack with the given SSID.
 *
 * @param ssid  SSID for the fake AP. Must not be NULL.
 */
void evil_twin_start_attack(const char *ssid);

/**
 * @brief Start an Evil Twin attack using an optional target BSSID.
 *
 * @param ssid  SSID for the fake AP. Must not be NULL.
 * @param bssid Target AP BSSID, or NULL to use the C5 AP MAC.
 */
void evil_twin_start_attack_with_bssid(const char *ssid, const uint8_t *bssid);

/**
 * @brief Start an Evil Twin attack using a target BSSID and channel.
 *
 * @param ssid     SSID for the fake AP. Must not be NULL.
 * @param bssid    Target AP BSSID, or NULL to use the configured AP MAC.
 * @param channel  Target AP channel, or 0 to retain legacy behavior.
 */
void evil_twin_start_attack_with_bssid_channel(const char *ssid,
                                               const uint8_t *bssid,
                                               uint8_t channel);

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
 * @brief Reset the temporary captive portal submissions on the C5.
 */
void evil_twin_reset_submissions(void);

/**
 * @brief Return the number of temporary submissions held by the C5.
 */
size_t evil_twin_get_submission_count(void);

/**
 * @brief Fetch one submission as a JSON object from the C5.
 *
 * @param index         Zero-based submission index.
 * @param[out] out_buf  Buffer to store the JSON object.
 * @param len           Size of the output buffer.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_get_submission(size_t index, char *out_buf, size_t len);

/**
 * @brief Return whether the captive-portal session has an active SPI session.
 */
bool evil_twin_is_hotspot_active(void);

/**
 * @brief Read the current C5 access-point MAC address.
 *
 * @param[out] out_mac Six-byte AP MAC address.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_get_hotspot_mac(uint8_t out_mac[6]);

/**
 * @brief Read the number of stations currently connected to the C5 AP.
 *
 * @param[out] out_count Connected station count.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_get_hotspot_client_count(uint8_t *out_count);

/**
 * @brief Read the current hotspot stations, including MAC address and RSSI.
 *
 * @param[out] out_clients Destination array.
 * @param capacity Number of entries available in out_clients.
 * @param[out] out_count Number of entries written.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_get_hotspot_clients(evil_twin_hotspot_client_t out_clients[],
                                        size_t capacity,
                                        size_t *out_count);

/**
 * @brief Check whether a custom template directory name is valid.
 *
 * Rejects hidden names (leading dot), path separators, and control characters.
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
 * @brief Load all valid custom template directories sorted alphabetically.
 *
 * A valid directory contains a UTF-8 index.html file. If present, a valid
 * UTF-8 thank_you.html file is exposed through has_thanks. If more than
 * EVIL_TWIN_CATALOG_MAX valid directories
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
 * @brief List the alphabetically first valid custom template directory names.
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
 * @brief Append a captive portal submission JSON object to the SD card.
 *
 * @param submission_json  JSON object containing submitted fields.
 * @return ESP_OK on verified save, error code otherwise.
 */
esp_err_t evil_twin_save_submission(const char *submission_json);

#ifdef __cplusplus
}
#endif

#endif // EVIL_TWIN_H
