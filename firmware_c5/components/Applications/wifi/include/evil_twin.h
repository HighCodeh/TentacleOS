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

/**
 * @brief Start an evil twin attack using the default captive portal template.
 *
 * @param ssid  SSID to broadcast for the rogue access point.
 */
esp_err_t evil_twin_start_attack(const char *ssid);

/**
 * @brief Start an Evil Twin attack using an optional target BSSID.
 *
 * @param ssid  SSID for the fake AP. Must not be NULL.
 * @param bssid Target AP BSSID, or NULL to use the C5 AP MAC.
 */
esp_err_t evil_twin_start_attack_with_bssid(const char *ssid, const uint8_t *bssid);

/**
 * @brief Start an evil twin attack with a custom captive portal template.
 *
 * @param ssid           SSID to broadcast for the rogue access point.
 * @param template_path  Path to the custom HTML template file.
 */
esp_err_t evil_twin_start_attack_with_template(const char *ssid, const char *template_path);

/**
 * @brief Start an Evil Twin attack with a template and optional target BSSID.
 */
esp_err_t evil_twin_start_attack_with_template_bssid(const char *ssid,
                                                     const char *template_path,
                                                     const uint8_t *bssid);

/**
 * @brief Start an Evil Twin attack with a template, BSSID and target channel.
 */
esp_err_t evil_twin_start_attack_with_template_bssid_channel(const char *ssid,
                                                             const char *template_path,
                                                             const uint8_t *bssid,
                                                             uint8_t channel);

/**
 * @brief Start an evil twin attack on a background task (non-blocking).
 *
 * Returns immediately; the ~1.5 s Wi-Fi/AP switch and DNS/HTTP bring-up run on a
 * task so the SPI dispatch is not blocked (which would time out the P4's start
 * command and let the session watchdog kill the portal).
 *
 * @param ssid           SSID to broadcast for the rogue access point.
 * @param template_path  Custom portal template path, or NULL for the default.
 */
esp_err_t evil_twin_start_attack_async(const char *ssid, const char *template_path);

/**
 * @brief Start an Evil Twin attack asynchronously using an optional target BSSID.
 */
esp_err_t evil_twin_start_attack_async_with_bssid(const char *ssid,
                                                  const char *template_path,
                                                  const uint8_t *bssid);

/**
 * @brief Start an Evil Twin attack asynchronously with a BSSID and target channel.
 */
esp_err_t evil_twin_start_attack_async_with_bssid_channel(const char *ssid,
                                                          const char *template_path,
                                                          const uint8_t *bssid,
                                                          uint8_t channel);

/**
 * @brief Stop the evil twin attack and release resources.
 */
void evil_twin_stop_attack(void);

/**
 * @brief Reset temporary captive portal submissions.
 */
void evil_twin_reset_submissions(void);

/**
 * @brief Return the number of temporary captive portal submissions.
 */
size_t evil_twin_get_submission_count(void);

/**
 * @brief Copy a chunk of one temporary submission JSON object.
 *
 * @param index       Zero-based submission index.
 * @param offset      Byte offset within the JSON object.
 * @param[out] out    Output buffer.
 * @param capacity    Output buffer capacity.
 * @param[out] out_len Number of bytes copied.
 * @param[out] out_total_size Total JSON object size.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_get_submission_chunk(size_t index,
                                         size_t offset,
                                         uint8_t *out,
                                         size_t capacity,
                                         size_t *out_len,
                                         size_t *out_total_size);

/**
 * @brief Begin receiving a captive portal login template over chunked transfer.
 *
 * @param total_size  Total size of the template in bytes.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_tmpl_begin(uint16_t total_size);

/**
 * @brief Begin receiving a captive portal template into the selected slot.
 *
 * @param total_size  Total size of the template in bytes.
 * @param slot        SPI_WIFI_EVIL_TWIN_TMPL_INDEX (0) or SPI_WIFI_EVIL_TWIN_TMPL_THANKS (1).
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_tmpl_begin_slot(uint16_t total_size, uint8_t slot);

/**
 * @brief Receive a chunk of the active captive portal template upload.
 *
 * @param data  Pointer to the chunk data.
 * @param len   Length of the chunk in bytes.
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t evil_twin_tmpl_chunk(const uint8_t *data, uint8_t len);

/**
 * @brief Clear uploaded template slot(s) and fall back to C5 flash defaults.
 *
 * @param slot  SPI_WIFI_EVIL_TWIN_TMPL_INDEX (0), _THANKS (1), or _ALL (2).
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG for an unknown slot.
 */
esp_err_t evil_twin_tmpl_clear(uint8_t slot);

#ifdef __cplusplus
}
#endif

#endif // EVIL_TWIN_H
