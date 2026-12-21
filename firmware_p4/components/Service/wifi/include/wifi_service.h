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

#ifndef WIFI_SERVICE_H
#define WIFI_SERVICE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_wifi.h"
#include "wifi_region.h"

esp_err_t wifi_service_get_region(wifi_region_state_t *out_state);
esp_err_t wifi_service_set_region(const char *code, wifi_region_state_t *out_state);

#define WIFI_SCAN_LIST_SIZE      64
#define WIFI_AP_CONFIG_FILE      "config/wifi/wifi_ap.conf"
#define WIFI_KNOWN_NETWORKS_FILE "storage/wifi/know_networks.json"

/**
 * @brief Initialize the Wi-Fi subsystem.
 */
void wifi_service_init(void);

/**
 * @brief Deinitialize the Wi-Fi subsystem and release resources.
 */
void wifi_service_deinit(void);

/**
 * @brief Stop the Wi-Fi radio.
 */
void wifi_service_stop(void);

/**
 * @brief Start the Wi-Fi radio.
 */
void wifi_service_start(void);

/**
 * @brief Switch Wi-Fi to hotspot mode with the given SSID.
 *
 * @param new_ssid  SSID for the new access point.
 */
void wifi_service_change_to_hotspot(const char *new_ssid);

/**
 * @brief Connect to an access point.
 *
 * @param ssid      Target network SSID.
 * @param password  NULL to reuse saved credentials; empty string for an open network.
 * @return
 *   - ESP_OK when the connection request is accepted
 *   - ESP_ERR_NOT_FOUND if saved credentials were requested but are absent
 *   - ESP_ERR_INVALID_ARG for invalid SSID/password lengths
 */
esp_err_t wifi_service_connect_to_ap(const char *ssid, const char *password);

/**
 * @brief Check if the device is connected to an access point.
 *
 * @return true if connected, false otherwise.
 */
bool wifi_service_is_connected(void);

/**
 * @brief Check if the Wi-Fi subsystem is active.
 *
 * @return true if active, false otherwise.
 */
bool wifi_service_is_active(void);

/**
 * @brief Read the current IPv4 address from the C5 network interface.
 *
 * @param interface  0
 * for station, 1 for access point.
 * @param[out] out_ip Four IPv4 octets.
 * @return ESP_OK on
 * success, or an error code.
 */
esp_err_t wifi_service_get_ip(uint8_t interface, uint8_t out_ip[4]);

/**
 * @brief Get the SSID of the currently connected access point.
 *
 * @return Pointer to the SSID string, or NULL if not connected.
 */
const char *wifi_service_get_connected_ssid(void);

/**
 * @brief Scan for nearby access points.
 */
esp_err_t wifi_service_scan(void);

/**
 * Run a configured scan on the C5.
 * band: 0 dual, 1 2.4 GHz, 2 5 GHz. Dwell values of zero
 * use safe defaults.
 */
esp_err_t
wifi_service_scan_ex(uint8_t band, bool passive, uint16_t dwell_min_ms, uint16_t dwell_max_ms);

/**
 * @brief Get the number of access points found in the last scan.
 *
 * @return Number of access points.
 */
uint16_t wifi_service_get_ap_count(void);

/**
 * @brief Get the record for an access point by index.
 *
 * @param index  Index into the scan results.
 * @return Pointer to the AP record, or NULL if index is out of range.
 */
wifi_ap_record_t *wifi_service_get_ap_record(uint16_t index);

/**
 * @brief Save the full AP configuration to persistent storage.
 *
 * @param ssid      AP SSID. Must not be NULL.
 * @param password  AP password, or NULL for open network.
 * @param max_conn  Maximum number of connected stations.
 * @param ip_addr   Static IP address string, or NULL for default.
 * @param enabled   Whether the AP should be enabled.
 * @return
 *   - ESP_OK on success
 *   - ESP_ERR_INVALID_ARG if ssid is NULL
 *   - ESP_ERR_NO_MEM on allocation failure
 */
esp_err_t wifi_service_save_ap_config(
    const char *ssid, const char *password, uint8_t max_conn, const char *ip_addr, bool enabled);

/**
 * @brief Enable or disable the Wi-Fi AP.
 *
 * @param enabled  true to enable, false to disable.
 * @return ESP_OK on success, or an error code.
 */
esp_err_t wifi_service_set_enabled(bool enabled);

/**
 * @brief Set the AP SSID.
 *
 * @param ssid  New SSID string.
 * @return ESP_OK on success, or an error code.
 */
esp_err_t wifi_service_set_ap_ssid(const char *ssid);

/**
 * @brief Set the AP password.
 *
 * @param password  New password string.
 * @return ESP_OK on success, or an error code.
 */
esp_err_t wifi_service_set_ap_password(const char *password);

/**
 * @brief Set the AP maximum connection count.
 *
 * @param max_conn  Maximum number of simultaneous connections.
 * @return ESP_OK on success, or an error code.
 */
esp_err_t wifi_service_set_ap_max_conn(uint8_t max_conn);

/**
 * @brief Set the AP static IP address.
 *
 * @param ip_addr  IP address string.
 * @return ESP_OK on success, or an error code.
 */
esp_err_t wifi_service_set_ap_ip(const char *ip_addr);

/**
 * @brief Enable promiscuous (monitor) mode.
 *
 * @param cb      Callback for received frames.
 * @param filter  Promiscuous filter, or NULL for no filter.
 */
void wifi_service_promiscuous_start(wifi_promiscuous_cb_t cb, wifi_promiscuous_filter_t *filter);

/**
 * @brief Disable promiscuous (monitor) mode.
 */
void wifi_service_promiscuous_stop(void);

/**
 * @brief Start channel hopping across all Wi-Fi channels.
 */
void wifi_service_start_channel_hopping(void);

/**
 * @brief Stop channel hopping.
 */
void wifi_service_stop_channel_hopping(void);

#ifdef __cplusplus
}
#endif

#endif // WIFI_SERVICE_H
